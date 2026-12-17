// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#import "Remote.h"
@interface APVideo : NSObject
- (instancetype)initWithLayer:(CAMetalLayer *)layer config:(NSDictionary *)config;
- (void)updateRefreshInterval:(double)seconds;
- (bool)prepareHeader:(const uint8_t *)bytes length:(size_t)size;
- (bool)submit:(uint8_t *)bytes length:(size_t)size lost:(int)lost repaired:(bool)repaired;
- (NSDictionary *)stats;
- (NSArray *)records;
- (void)finish;
@end
