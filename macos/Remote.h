// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#import <Foundation/Foundation.h>
#import <QuartzCore/CAMetalLayer.h>

NS_ASSUME_NONNULL_BEGIN
typedef void (^APResult)(NSDictionary<NSString *,id> *);
typedef struct {
    uint32_t buttons;
    int16_t lx, ly, rx, ry;
    uint8_t l2, r2;
    int16_t touchX, touchY;
} APInput;

@interface APRemote : NSObject
+ (BOOL)initializeCore;
+ (NSString *)deviceCode;
+ (void)list:(NSString *)access result:(APResult)result;
+ (BOOL)wake:(NSString *)address key:(NSData *)key ps5:(BOOL)ps5;
- (BOOL)discover:(APResult)result;
- (void)pair:(NSDictionary<NSString *,id> *)config result:(APResult)result;
- (void)start:(NSDictionary<NSString *,id> *)config layer:(CAMetalLayer *)layer event:(APResult)event;
- (void)updateRefreshInterval:(double)seconds;
- (void)stop:(BOOL)sleep;
- (void)unlock:(NSString *)code;
- (void)home;
- (void)input:(APInput)state;
- (void)microphone:(BOOL)enabled;
- (void)samples:(NSData *)pcm;
@property(nonatomic) int volume;
- (NSDictionary<NSString *,id> *)stats;
- (NSArray<NSArray<NSNumber *> *> *)records;
@end
FOUNDATION_EXPORT BOOL APVideoTest(void);
NS_ASSUME_NONNULL_END
