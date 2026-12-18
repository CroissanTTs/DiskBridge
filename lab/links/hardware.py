"""Read-only macOS inventory for the two explicitly named benchmark volumes."""

import hashlib
import json
import os
from pathlib import Path
import plistlib
import re
import subprocess

PROJECT = Path(__file__).resolve().parents[2]
LABELS = {'NTFS': 'DB-NTFS', 'APFS': 'DB-APFS'}
PART_BYTES = 255693160448
_identity = PROJECT / "本地留存" / "authorized-media.json"
_pins = json.loads(_identity.read_text()) if _identity.is_file() else {}
ORIGINAL_MAP = _pins.get("MAP")
ORIGINAL_APFS = _pins.get("APFS")


def require(ok, message):
    if not ok:
        raise ValueError(message)


def command(*args):
    return subprocess.check_output(args, timeout=45, stderr=subprocess.PIPE)


def du(*args):
    return plistlib.loads(command('/usr/sbin/diskutil', *args))


def info(device):
    require(re.fullmatch(r'disk\d+(s\d+)*', device), '无效磁盘编号')
    return du('info', '-plist', device)


def sha(value):
    return hashlib.sha256(value.encode()).hexdigest()


def nodes(tree):
    for entry in tree:
        yield entry
        yield from nodes(entry.get('_items', []))


def mbps(rate):
    match = re.search(r'(?i)([0-9]+(?:\.[0-9]+)?)\s*([gmk])b(?:it)?(?:/s|ps)\b', str(rate))
    if not match:
        return None
    return float(match[1]) * {'g': 1000, 'm': 1, 'k': 0.001}[match[2].lower()]


def usb_link(tree_path, buses):
    # Device names are not unique. Only accept a port matched to this medium.
    address = re.search(r'@([0-9a-fA-F]{1,8})(?:/[^/@]*)*$', tree_path)
    if not address:
        return None
    port = int(address[1], 16)
    candidates = [
        n
        for n in nodes(buses)
        if 'USBDeviceKeyLinkSpeed' in n
        and re.fullmatch(r'0x[0-9a-fA-F]{1,8}', str(n.get('USBKeyLocationID', '')))
        and int(n['USBKeyLocationID'], 16) == port
    ]
    if len(candidates) != 1:
        return None
    item = candidates[0]
    speed = item['USBDeviceKeyLinkSpeed']
    return {
        'label': speed,
        'mbps': mbps(speed),
        'device': item.get('_name', 'USB'),
        'port': item['USBKeyLocationID'],
        'source': 'SPUSBHostDataType / USBDeviceKeyLinkSpeed',
    }


def profiler(key):
    return json.loads(command('/usr/sbin/system_profiler', key, '-json')).get(key, [])


def link_details(disk):
    if disk['BusProtocol'] == 'USB':
        link = usb_link(disk.get('DeviceTreePath', ''), profiler('SPUSBHostDataType'))
        if link:
            return link
    else:
        # An external NVMe over PCIe may be tunneled over Thunderbolt. A host
        # port's rated speed is not an observed speed for the SSD.
        items = [
            i for i in nodes(profiler('SPNVMeDataType')) if i.get('bsd_name') == disk['DeviceIdentifier']
        ]
        if len(items) == 1:
            n = items[0]
            return {
                'label': '外接 NVMe · 端到端速率未确认',
                'device': n.get('device_model', n.get('_name', 'NVMe')),
                'mbps': None,
                'pcieWidth': n.get('link_width'),
                'pcieRate': n.get('link_speed'),
                'source': 'SPNVMeDataType / bsd_name',
            }
    return {
        'label': '未确认',
        'mbps': None,
        'source': 'diskutil',
        'device': disk.get('IORegistryEntryName', '外接盘'),
    }


def provider(mounts, device, root):
    hits = [s for s in mounts.splitlines() if s.startswith('/dev/' + device + ' on ')]
    require(len(hits) == 1, '卷挂载记录缺失或重复')
    match = re.fullmatch(
        re.escape('/dev/' + device + ' on ' + root) + r' \(([a-z0-9]+)(?:, [^\n]+)?\)', hits[0]
    )
    require(match, '卷挂载路径与设备不匹配')
    return match[1]


def check_run(state, scenario, expected, other):
    require(state['token'] == expected, '连接、卷、驱动或链路已变化，请重新预检')
    require(state['original'] or other, '与原测试盘不同，未允许在新设备测试')
    require(state['ready'], '有卷不可写、驱动不确定、设备异常或空间不足')
    require(scenario in ('cable', 'tb4', 'driver'), '测试组无效')
    if scenario == 'cable':
        require(
            state['bus'] == 'USB' and (state['link'].get('mbps') or 0) > 480,
            '尚未确认更高速的 USB 连接。保留预检结果，请检查端口与线材',
        )


def version(bundle):
    if not bundle.is_file():
        return None
    return plistlib.loads(bundle.read_bytes()).get('CFBundleShortVersionString')


class InactiveMedia(ValueError):
    """The requested pair cannot currently be used for a speed run."""


def disk_pair():
    table = du('list', '-plist', 'external', 'physical')['AllDisksAndPartitions']
    if table == []:
        raise InactiveMedia('未检测到外接物理盘。复测时只接准备好的测试盘。')
    ct = du('apfs', 'list', '-plist')['Containers']
    candidates = []
    for d in table:
        parts = d.get('Partitions', [])
        nt = [
            p
            for p in parts
            if p.get('VolumeName') == LABELS['NTFS'] and p.get('Content') == 'Microsoft Basic Data'
        ]
        if len(nt) != 1:
            continue
        for part in [p for p in parts if p.get('Content') == 'Apple_APFS']:
            stores = [
                c
                for c in ct
                if [p['DeviceIdentifier'] for p in c.get('PhysicalStores', [])] == [part['DeviceIdentifier']]
            ]
            if len(stores) != 1:
                continue
            container = stores[0]
            ap = [
                v
                for v in container.get('Volumes', [])
                if v.get('Name') == LABELS['APFS'] and not v.get('Roles')
            ]
            if len(ap) == 1:
                candidates.append((d, nt[0], part, container, ap[0]))
    require(len(candidates) == 1, '没有唯一匹配的外接 DB-NTFS 和 DB-APFS 双分区盘')
    disk, nt, part, container, ap = candidates[0]
    require(nt['Size'] == part['Size'] == container['CapacityCeiling'], '两个分区的物理容量不一致')
    device = disk['DeviceIdentifier']
    require(re.fullmatch('disk[0-9]+', device), '物理盘编号不可信')
    require(all(re.fullmatch(device + r's\d+', p['DeviceIdentifier']) for p in (nt, part)), '分区关联异常')
    media = info(device)
    require(
        media.get('Internal') is False
        and not media.get('OSInternalMedia')
        and media.get('WholeDisk') is True,
        '仅允许明确识别的外接物理盘',
    )
    require(media.get('VirtualOrPhysical') == 'Physical' and not disk.get('OSInternal'), '拒绝内置盘和虚拟盘')
    apfs = info(ap['DeviceIdentifier'])
    require(apfs['ParentWholeDisk'] == container['ContainerReference'], 'APFS 容器不匹配')
    ntfs = info(nt['DeviceIdentifier'])
    require(
        ntfs.get('DiskUUID') == nt.get('DiskUUID') and ntfs['ParentWholeDisk'] == device, 'NTFS 分区不匹配'
    )
    ids = [p.get('DiskUUID', '').upper() for p in disk['Partitions']]
    require(all(ids) and len(set(ids)) == len(ids), '缺少唯一分区标识')
    apid = apfs.get('VolumeUUID', '').upper()
    require(apid, '缺少 APFS 卷标识')
    original = sha('|'.join(ids)) == ORIGINAL_MAP and sha(apid) == ORIGINAL_APFS and nt['Size'] == PART_BYTES
    return media, {'NTFS': ntfs, 'APFS': apfs}, nt['Size'], original, sha('|'.join(ids + [apid]))


def bridge_identity_ok(volume, driver, rw, status, active):
    # On this USB SSD diskutil falls back to MS-DOS despite the active FSKit
    # mount. Trust only the signed bridge's report for this exact mount.
    kind = (volume.get('FilesystemType') or '').lower()
    valid_kind = kind in ('ntfs', 'diskbridgentfs', '') or (
        kind == 'msdos' and volume.get('Content') == 'Microsoft Basic Data'
    )
    return bool(
        driver == 'diskbridgentfs'
        and valid_kind
        and all(status.get(k) is True for k in ('installed', 'enabled', 'locationMatches', 'groupAvailable'))
        and status.get('otherNTFS') is False
        and active.get('bsd') == volume['DeviceIdentifier']
        and re.fullmatch(
            r'[a-fA-F0-9]{8}(?:-[a-fA-F0-9]{4}){3}-[a-fA-F0-9]{12}', str(active.get('token', ''))
        )
        and all(type(active.get(k)) is bool for k in ('writing', 'canGrant', 'nextWrite'))
        and (
            active.get('mode') == 'read-only'
            if not rw
            else (active.get('mode') == 'read-write' and not active.get('reason') and not active['canGrant'])
        )
    )


def probe():
    disk, volumes, size, original, layout = disk_pair()
    missing = [LABELS[key] for key in LABELS if volumes[key].get('MountPoint') == '']
    if missing:
        detail = '两个数据卷均未挂载' if len(missing) == 2 else missing[0] + ' 未挂载'
        raise InactiveMedia(
            ('原测试盘' if original else '双分区设备')
            + '仍可见，'
            + detail
            + '。若已正常推出，无需再次推出。需要测速时先确认两卷挂载状态。'
        )
    mounts = command('/sbin/mount').decode()
    ids = plistlib.loads(command('/usr/sbin/ioreg', '-r', '-c', 'IOMedia', '-d', '1', '-a'))
    entries = [i.get('IORegistryEntryID') for i in ids if i.get('BSD Name') == disk['DeviceIdentifier']]
    require(len(entries) == 1 and type(entries[0]) is int, '无法核实本次硬盘连接')
    result = {
        'bus': disk['BusProtocol'],
        'disk': disk['DeviceIdentifier'],
        'original': original,
        'partitionBytes': size,
        'link': link_details(disk),
        'volumes': {},
        'layoutHash': layout,
        'os': command('/usr/bin/sw_vers', '-productVersion').decode().strip(),
        'model': command('/usr/sbin/sysctl', '-n', 'hw.model').decode().strip(),
    }
    healthy = (
        disk.get('SMARTStatus') in (None, 'Verified', 'Not Supported') and disk.get('WritableMedia') is True
    )
    ready = healthy
    for key, v in volumes.items():
        path = Path('/Volumes') / LABELS[key]
        require(
            v.get('MountPoint') == str(path)
            and v.get('VolumeName') == LABELS[key]
            and v.get('Internal') is False
            and not v.get('OSInternalMedia')
            and not v.get('Locked')
            and not v.get('APFSSnapshot')
            and path.resolve() == path
            and path.is_mount(),
            '受保护的卷或挂载点不匹配',
        )
        driver = provider(mounts, v['DeviceIdentifier'], str(path))
        kind = (v.get('FilesystemType') or '').lower()
        require(
            (
                key == 'NTFS'
                and (
                    driver == 'diskbridgentfs'
                    or (driver in ('ntfs', 'volisle') and kind in ('ntfs', 'volisle'))
                )
            )
            or (key == 'APFS' and driver == 'apfs' and kind == 'apfs'),
            '文件系统类型不匹配',
        )
        stat = os.statvfs(path)
        free = stat.f_bavail * stat.f_frsize
        rw = (
            v.get('WritableVolume') is True
            and v.get('WritableMedia') is True
            and not (stat.f_flag & os.ST_RDONLY)
        )
        entry = {
            'path': str(path),
            'device': v['DeviceIdentifier'],
            'stDev': path.stat().st_dev,
            'provider': driver,
            'rw': rw,
            'freeBytes': free,
        }
        result['volumes'][key] = entry
        ready = ready and rw and free > 4 * 2**30 and entry['stDev'] != PROJECT.stat().st_dev
    nt = result['volumes']['NTFS']
    driver = nt['provider']
    result['driver'] = driver
    result['driverVersion'] = None
    if driver == 'volisle':
        result['driverVersion'] = version(Path('/Applications/Volisle.app/Contents/Info.plist'))
    if driver == 'diskbridgentfs':
        app = PROJECT / 'dist/DiskBridge.app/Contents'
        result['driverVersion'] = version(app / 'Info.plist')
        try:
            status = json.loads(command(app / 'Helpers/DiskBridgeControl', 'status'))
            active = json.loads(
                command(app / 'Helpers/DiskBridgeControl', 'volume', nt['device'], nt['path'])
            )
        except (OSError, ValueError, KeyError, subprocess.SubprocessError) as exc:
            raise ValueError('无法核实盘桥 NTFS 挂载会话') from exc
        require(
            bridge_identity_ok(volumes['NTFS'], driver, nt['rw'], status, active),
            '卷类型、连接或盘桥会话不匹配',
        )
        nt['sessionSHA256'] = sha(active['token'])
        ready = (
            ready and active['nextWrite'] and active['mode'] == 'read-write' and not active.get('recovery')
        )
    result['ready'] = bool(
        ready and result['driverVersion'] and nt['stDev'] != result['volumes']['APFS']['stDev']
    )
    stable = {k: v for k, v in result.items() if k != 'volumes'}
    stable['mounts'] = [
        {k: v for k, v in item.items() if k != 'freeBytes'} for item in result['volumes'].values()
    ]
    result['token'] = sha(json.dumps([entries[0], stable], sort_keys=True))[:16]
    return result
