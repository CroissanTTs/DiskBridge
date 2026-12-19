"""Synthetic project data. Exercise NTFS space refusal, atomic save, crash and replay."""

import hashlib
import io
import json
import struct
import xml.etree.ElementTree as ET
import zipfile

from check import (
    Client,
    blob,
    finish,
    i,
    mounted,
    opaque,
    q,
    run,
    sample,
    seed,
    session,
    sha,
    tools,
    word,
)
from durable import abrupt, send_group
from live import prep, remove_fixture


def docx(text):
    # Minimal OPC package. No office suite is launched.
    result = io.BytesIO()
    parts = {
        "[Content_Types].xml": '<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types"><Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/><Default Extension="xml" ContentType="application/xml"/><Override PartName="/word/document.xml" ContentType="application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml"/></Types>',
        "_rels/.rels": '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships"><Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument" Target="word/document.xml"/></Relationships>',
        "word/document.xml": '<w:document xmlns:w="http://schemas.openxmlformats.org/wordprocessingml/2006/main"><w:body><w:p><w:r><w:t>'
        + text
        + "</w:t></w:r></w:p></w:body></w:document>",
    }
    with zipfile.ZipFile(result, "w") as z:
        for name, data in parts.items():
            z.writestr(zipfile.ZipInfo(name), data.encode())
    return result.getvalue()


def check_docx(data, text):
    with zipfile.ZipFile(io.BytesIO(data)) as f:
        assert f.testzip() is None
        node = ET.fromstring(f.read("word/document.xml"))
        assert "".join(node.itertext()) == text


def create(c, parent, name, payload):
    handle = c.make(parent, name)
    parts = [(pos, payload[pos : pos + (1 << 20)], 0) for pos in range(0, len(payload), 1 << 20)]
    send_group(c, handle, parts)
    return handle


def read_all(c, parent, name, length):
    entry = c.lookup(parent, name)
    body = b"".join(c.read(entry, off, 1 << 20) for off in range(0, length, 1 << 20))
    assert len(body) == length and c.read(entry, length, 128) == b""
    return body


def size(c, handle, n, code):
    c.call(2, blob(handle) + i(0, 0, 0, 1) + q(n) + i(0, 0, 0), wants=code)


def case(root):
    disk = sample(root)
    side = b"pre-existing opaque companion" + seed[570:4500]
    (root / "companion").write_bytes(side)
    run(tools / "ntfscp", disk, root / "companion", "/._old.bin")
    assert run(tools / "ntfscat", disk, "/._old.bin") == side
    # A mixed-size workspace including a package, tiny settings and an unaligned large object.
    doc = "设计说明.docx"
    text = "保留的版本 Ⅱ，测试中文、数字 123 和空格。"
    v1, v2 = docx("第一版"), docx(text)
    stream = hashlib.shake_256(b"deterministic project asset").digest((5 << 20) + 277)
    config = json.dumps(
        {"name": "工程测试", "version": 2, "sha256": sha(stream)},
        sort_keys=True,
        ensure_ascii=False,
    ).encode()
    with abrupt(root) as c:
        folder = opaque(c.call(9, blob(c.root) + blob("工程") + i(0, 0, 0, 0, 0, 0))[4:])
        create(c, folder, "资源.bin", stream)
        create(c, folder, "project.json", config)
        old = create(c, folder, doc, v1)
        # Query the volume then ask for more clusters than exist, without filling the host.
        stats = c.call(18, blob(c.root))
        pos = 88 if word(stats) else 4
        total, free = struct.unpack_from(">QQ", stats, pos)
        assert 1 << 30 < free < total - (1 << 20) and total <= 10 << 30
        size(c, old, total, 28)
        assert read_all(c, folder, doc, len(v1)) == v1
        after = c.call(18, blob(c.root))
        assert struct.unpack_from(">QQ", after, pos) == (total, free)
        print("PASS NTFS ENOSPC returned, original package and free space unchanged")
        # Restore a prior length and verify extension cannot disclose the truncated data.
        x = create(c, folder, "scratch", seed)
        size(c, x, 16380, 0)
        size(c, x, len(seed), 0)
        assert read_all(c, folder, "scratch", len(seed)) == seed[:16380] + bytes(len(seed) - 16380)
        c.call(12, blob(folder) + blob("scratch"))
        print("PASS truncate, regrow, zero-filled tail, remove")
        create(c, folder, "staging", v2)
        c.call(14, blob(folder) + blob("staging") + blob(folder) + blob(doc))
        # No further calls before abrupt process termination.
    with session(root, "client"):
        c = Client(root)
        folder = c.lookup(c.root, "工程")
        c.call(3, blob(folder) + blob("staging"), wants=2)
        c.call(3, blob(folder) + blob("scratch"), wants=2)
        for name, bytes_ in [(doc, v2), ("资源.bin", stream), ("project.json", config)]:
            assert read_all(c, folder, name, len(bytes_)) == bytes_
        c.close()
    finish(
        root,
        disk,
        {
            "old.bin": seed,
            "._old.bin": side,
            "工程/" + doc: v2,
            "工程/资源.bin": stream,
            "工程/project.json": config,
        },
    )
    check_docx(run(tools / "ntfscat", disk, "/工程/" + doc), text)
    print("PASS atomic DOCX replacement survives abrupt exit, ZIP CRC and XML text match")
    print("PASS mixed project incl. unaligned asset, JSON and opaque existing companion retained")


if __name__ == "__main__":
    root = prep()
    try:
        case(root)
    finally:
        if not mounted(root):
            remove_fixture(root)
