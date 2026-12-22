// SPDX-License-Identifier: MIT
#import "SidebarList.h"
#import <CoreServices/CoreServices.h>

// Finder's public FavoriteVolumes API is deprecated. Keep it isolated and
// optional. A failure here must never change how a volume mounts or ejects.
// Do not edit Finder preferences or its private bookmark files.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

static NSString *const markerKey = @"app.diskbridge.direct.sidebar.v1";

@implementation DBVolumeRow
- (instancetype)initWithItem:(LSSharedFileListItemRef)item {
    if ((self = [super init])) {
        _identifier = LSSharedFileListItemGetID(item);
        _name = CFBridgingRelease(LSSharedFileListItemCopyDisplayName(item));
        id value = CFBridgingRelease(LSSharedFileListItemCopyProperty(item, (__bridge CFStringRef)markerKey));
        if ([value isKindOfClass:NSString.class]) _marker = [value copy];
        if (!_name) return nil;
    }
    return self;
}
@end

static LSSharedFileListRef volumeList(void) CF_RETURNS_RETAINED {
    return LSSharedFileListCreate(NULL, kLSSharedFileListFavoriteVolumes, NULL);
}

static NSArray *snapshot(LSSharedFileListRef list) {
    return CFBridgingRelease(LSSharedFileListCopySnapshot(list, NULL));
}

NSArray<DBVolumeRow *> *DBVolumeRows(void) {
    LSSharedFileListRef list = volumeList();
    if (!list) return nil;
    NSArray *items = snapshot(list);
    CFRelease(list);
    if (!items) return nil;
    NSMutableArray *rows = [NSMutableArray arrayWithCapacity:items.count];
    for (id object in items) {
        DBVolumeRow *row = [[DBVolumeRow alloc] initWithItem:(__bridge LSSharedFileListItemRef)object];
        if (!row) return nil;
        [rows addObject:row];
    }
    return rows;
}

BOOL DBInsertVolume(NSString *path, NSString *marker) {
    NSString *name = path.lastPathComponent;
    if (!name.length || !marker.length) return NO;
    LSSharedFileListRef list = volumeList();
    if (!list) return NO;
    NSArray *before = snapshot(list);
    if (!before) { CFRelease(list); return NO; }
    // Check again, since the user can pin a volume during a mount.
    for (id object in before) {
        NSString *label = CFBridgingRelease(LSSharedFileListItemCopyDisplayName(
            (__bridge LSSharedFileListItemRef)object));
        if (!label || [label caseInsensitiveCompare:name] == NSOrderedSame) {
            CFRelease(list);
            return label != nil;
        }
    }
    NSURL *url = [NSURL fileURLWithPath:path isDirectory:YES];
    NSDictionary *properties = @{markerKey:marker};
    LSSharedFileListItemRef item = LSSharedFileListInsertItemURL(
        list, kLSSharedFileListItemLast, (__bridge CFStringRef)name, NULL,
        (__bridge CFURLRef)url, (__bridge CFDictionaryRef)properties, NULL);
    if (!item) { CFRelease(list); return NO; }
    DBVolumeRow *row = [[DBVolumeRow alloc] initWithItem:item];
    BOOL fresh = YES;
    for (id object in before) {
        if (LSSharedFileListItemGetID((__bridge LSSharedFileListItemRef)object) == row.identifier)
            fresh = NO;
    }
    // Resolve only our new bookmark. Never reconnect a server to verify it.
    NSURL *target = CFBridgingRelease(LSSharedFileListItemCopyResolvedURL(item,
        kLSSharedFileListNoUserInteraction | kLSSharedFileListDoNotMountVolumes, NULL));
    BOOL ok = fresh && [row.marker isEqualToString:marker] &&
              [row.name isEqualToString:name] && target.isFileURL && [target.path isEqualToString:path];
    if (!ok && fresh && [row.marker isEqualToString:marker]) LSSharedFileListItemRemove(list, item);
    CFRelease(item);
    CFRelease(list);
    return ok;
}

BOOL DBRemoveVolume(uint32_t identifier, NSString *name, NSString *marker) {
    if (!marker.length || !name.length) return NO;
    LSSharedFileListRef list = volumeList();
    if (!list) return NO;
    NSArray *items = snapshot(list);
    BOOL ok = items != nil;
    for (id object in items) {
        LSSharedFileListItemRef item = (__bridge LSSharedFileListItemRef)object;
        if (LSSharedFileListItemGetID(item) != identifier) continue;
        DBVolumeRow *row = [[DBVolumeRow alloc] initWithItem:item];
        if ([row.marker isEqualToString:marker] && [row.name isEqualToString:name])
            ok = LSSharedFileListItemRemove(list, item) == noErr;
        break;
    }
    CFRelease(list);
    return ok;
}
#pragma clang diagnostic pop
