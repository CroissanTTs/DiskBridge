// SPDX-License-Identifier: MIT
#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN
@interface DBVolumeRow : NSObject
@property(nonatomic, readonly) uint32_t identifier;
@property(nonatomic, copy, readonly) NSString *name;
@property(nonatomic, copy, readonly, nullable) NSString *marker;
@end

FOUNDATION_EXPORT NSArray<DBVolumeRow *> * _Nullable DBVolumeRows(void);
FOUNDATION_EXPORT BOOL DBInsertVolume(NSString *path, NSString *marker);
FOUNDATION_EXPORT BOOL DBRemoveVolume(uint32_t identifier, NSString *name, NSString *marker);
NS_ASSUME_NONNULL_END
