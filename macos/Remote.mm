// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#import "Video.h"
#import <AVFoundation/AVFoundation.h>
#include <chiaki/opusdecoder.h>
#include <chiaki/opusencoder.h>
#include <chiaki/discoveryservice.h>
#include <chiaki/remote/holepunch.h>
#include <atomic>
#include <algorithm>
#include <memory>

// One producer (Opus) and one consumer (Core Audio). Do not allocate or lock
// in the render callback. Only the reader advances the read cursor.
struct Sound {
    static constexpr unsigned capacity = 16384;
    int16_t pcm[capacity];
    std::atomic<unsigned> read{0}, write{0};
    std::atomic<int> volume{128};
    std::atomic<uint64_t> rendered{0}, signal{0};
    unsigned channels = 0;
    void append(const int16_t *p, unsigned frames) {
        unsigned w = write, n = frames * channels;
        if (n > capacity || w - read > capacity - n) return;
        for (unsigned i = 0; i < n; ++i) pcm[(w+i)%capacity] = p[i];
        write = w+n;
    }
    void play(unsigned frames, AudioBufferList *out) {
        unsigned r = read, w = write;
        if (w-r > 3840*channels) r = w - 1440*channels;
        float gain = volume / (128.f * 32768.f);
        unsigned start = r, audible = 0;
        for (unsigned f = 0; f < frames; ++f) {
            for (unsigned i = 0; i < out->mNumberBuffers; ++i)
                ((float *)out->mBuffers[i].mData)[f] = r == w ? 0 : pcm[(r+i)%capacity] * gain;
            if (r != w) { if (pcm[r%capacity] && gain > 0) ++audible; r += channels; }
        }
        rendered += (r - start)/channels;
        signal += audible;
        read = r;
    }
};

static NSString *string(const char *s) { return s ? ([NSString stringWithUTF8String:s] ?: @"") : @""; }
static NSDictionary *registration(const ChiakiRegisteredHost &h)
{
    return @{@"server_mac":[NSData dataWithBytes:h.server_mac length:6],
        @"server_nickname":string(h.server_nickname), @"target":@(h.target),
        @"rp_key":[NSData dataWithBytes:h.rp_key length:sizeof h.rp_key],
        @"rp_regist_key":[NSData dataWithBytes:h.rp_regist_key length:sizeof h.rp_regist_key],
        @"rp_key_type":@(h.rp_key_type)};
}
static void publish(APResult target, NSDictionary *data)
{
    dispatch_async(dispatch_get_main_queue(), ^{ target(data); });
}
@implementation APRemote {
    ChiakiLog _log;
    ChiakiSession _session;
    ChiakiDiscoveryService _discovery;
    ChiakiRegist _registration;
    ChiakiOpusDecoder _decoder;
    ChiakiOpusEncoder _encoder;
    ChiakiHolepunchSession _hole;
    APResult _event;
    APVideo *_video;
    AVAudioEngine *_audio;
    std::shared_ptr<Sound> _sound;
    ChiakiControllerState _input;
    int _touch;
    bool _discovering, _pairing, _running, _connectedMic, _sending;
    std::atomic<bool> _cancel;
    NSString *_reason;
}
+ (BOOL)initializeCore { return chiaki_lib_init() == CHIAKI_ERR_SUCCESS; }
+ (NSString *)deviceCode
{
    char code[CHIAKI_DUID_STR_SIZE] = {};
    size_t n = sizeof(code);
    return chiaki_holepunch_generate_client_device_uid(code, &n) ? @"" : string(code);
}
- (instancetype)init
{
    if (!(self = [super init])) return nil;
    chiaki_log_init(&_log, 0, nullptr, nullptr);
    _sound = std::make_shared<Sound>();
    chiaki_controller_state_set_idle(&_input);
    _touch = -1;
    return self;
}
+ (void)list:(NSString *)access result:(APResult)result
{
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0), ^{
        ChiakiLog log;
        chiaki_log_init(&log, 0, nullptr, nullptr);
        ChiakiHolepunchDeviceInfo *devices = nullptr;
        size_t count = 0;
        auto err = chiaki_holepunch_list_devices(access.UTF8String, CHIAKI_HOLEPUNCH_CONSOLE_TYPE_PS5,
            &devices, &count, &log);
        NSMutableArray *rows = [NSMutableArray array];
        if (!err) for (size_t i = 0; i < count; i++) {
            auto &d = devices[i];
            if (d.remoteplay_enabled) [rows addObject:@{@"name":string(d.device_name),
                @"duid":[NSData dataWithBytes:d.device_uid length:sizeof d.device_uid]}];
        }
        if (devices) chiaki_holepunch_free_device_list(&devices);
        publish(result, @{@"devices":rows, @"unauthorized":@(err == CHIAKI_ERR_HTTP_UNAUTHORIZED),
            @"failed":@(err != CHIAKI_ERR_SUCCESS), @"count":@(count)});
    });
}
+ (BOOL)wake:(NSString *)address key:(NSData *)key ps5:(BOOL)ps5
{
    ChiakiLog log;
    chiaki_log_init(&log, 0, nullptr, nullptr);
    if (key.length != 16) return NO;
    char data[17] = {};
    memcpy(data, key.bytes, 16);
    char *end;
    auto credential = strtoull(data,&end,16);
    return end != data && !*end && !chiaki_discovery_wakeup(&log,nullptr,address.UTF8String,credential,ps5);
}
- (BOOL)discover:(APResult)result
{
    _event = result;
    ChiakiDiscoveryServiceOptions opts = {};
    opts.ping_ms = 3000;
    opts.hosts_max = 32;
    opts.host_drop_pings = 3;
    sockaddr_storage storage = {};
    auto addr = reinterpret_cast<sockaddr_in *>(&storage);
    addr->sin_family = AF_INET;
    addr->sin_addr.s_addr = INADDR_BROADCAST;
    opts.send_addr = &storage;
    opts.send_addr_size = sizeof(*addr);
    opts.cb_user = (__bridge void *)self;
    opts.cb = [](ChiakiDiscoveryHost *hosts, size_t n, void *ctx) {
        @autoreleasepool {
            NSMutableArray *rows = [NSMutableArray array];
            for (size_t i=0;i<n;i++) {
                auto &h = hosts[i];
                if (h.host_addr && h.host_id)
                    [rows addObject:@{@"address":string(h.host_addr),@"name":string(h.host_name),
                        @"mac":string(h.host_id).lowercaseString,@"ps5":@(chiaki_discovery_host_is_ps5(&h)),
                        @"standby":@(h.state == CHIAKI_DISCOVERY_HOST_STATE_STANDBY)}];
            }
            publish(((__bridge APRemote *)ctx)->_event,@{@"hosts":rows});
        }
    };
    _discovering = !chiaki_discovery_service_init(&_discovery,&opts,&_log);
    return _discovering;
}
- (void)pair:(NSDictionary *)config result:(APResult)result
{
    ChiakiRegistInfo info = {};
    info.host = [config[@"address"] UTF8String];
    info.target = (ChiakiTarget)[config[@"target"] intValue];
    info.pin = [config[@"pin"] intValue];
    NSData *account = config[@"account"];
    if (account.length == 8) memcpy(info.psn_account_id,account.bytes,8);
    else info.psn_online_id = [config[@"online"] UTF8String];
    _event = result;
    _pairing = !chiaki_regist_start(&_registration,&_log,&info,[](ChiakiRegistEvent *e,void *ctx) {
        @autoreleasepool {
            APRemote *owner = (__bridge APRemote *)ctx;
            NSDictionary *row = e->type == CHIAKI_REGIST_EVENT_TYPE_FINISHED_SUCCESS ?
                registration(*e->registered_host) : @{};
            dispatch_async(dispatch_get_main_queue(), ^{
                if (owner->_pairing) {
                    [owner stop:NO];
                    owner->_event(row);
                }
            });
        }
    },(__bridge void *)self);
    if (!_pairing) publish(result,@{});
}
- (void)configureAudio:(unsigned)channels rate:(unsigned)rate
{
    [_audio stop];
    if ((channels != 1 && channels != 2) || !rate) return;
    auto sound = _sound;
    sound->channels = channels;
    _audio = [AVAudioEngine new];
    AVAudioFormat *format = [[AVAudioFormat alloc] initStandardFormatWithSampleRate:rate channels:channels];
    AVAudioSourceNode *node = [[AVAudioSourceNode alloc] initWithFormat:format
        renderBlock:^OSStatus(BOOL *, const AudioTimeStamp *, AVAudioFrameCount n, AudioBufferList *out) {
            sound->play(n,out);
            return noErr;
        }];
    [_audio attachNode:node];
    [_audio connect:node to:_audio.mainMixerNode format:format];
    NSError *err = nil;
    if (![_audio startAndReturnError:&err]) publish(_event,@{@"audioError":@YES});
}
- (void)wire
{
    void *ctx = (__bridge void *)self;
    chiaki_opus_decoder_init(&_decoder,&_log);
    chiaki_opus_decoder_set_cb(&_decoder,[](uint32_t channels,uint32_t rate,void *p) {
        @autoreleasepool { [(__bridge APRemote *)p configureAudio:channels rate:rate]; }
    },[](int16_t *buf,size_t n,void *p) {
        ((__bridge APRemote *)p)->_sound->append(buf,n);
    },ctx);
    ChiakiAudioSink sink = {};
    chiaki_opus_decoder_get_sink(&_decoder,&sink);
    chiaki_session_set_audio_sink(&_session,&sink);
    chiaki_opus_encoder_init(&_encoder,&_log);
    ChiakiAudioHeader header = {};
    chiaki_audio_header_set(&header,2,16,48000,480);
    chiaki_opus_encoder_header(&header,&_encoder,&_session);
    chiaki_session_set_video_sample_cb(&_session,[](uint8_t *buf,size_t n,int32_t lost,bool repaired,void *p) {
        @autoreleasepool {
            return [((__bridge APRemote *)p)->_video submit:buf length:n lost:lost repaired:repaired];
        }
    },ctx);
    chiaki_session_set_event_cb(&_session,[](ChiakiEvent *e,void *p) {
        @autoreleasepool {
            APRemote *s = (__bridge APRemote *)p;
            switch (e->type) {
                case CHIAKI_EVENT_LOGIN_PIN_REQUEST:
                    publish(s->_event,@{@"pin":@YES,@"retry":@(e->login_pin_request.pin_incorrect)}); break;
                case CHIAKI_EVENT_CONNECTED: publish(s->_event,@{@"connected":@YES}); break;
                case CHIAKI_EVENT_REGIST: publish(s->_event,@{@"registration":registration(e->host)}); break;
                case CHIAKI_EVENT_QUIT: s->_reason = string(chiaki_quit_reason_string(e->quit.reason)); break;
                default: break;
            }
        }
    },ctx);
}
- (NSString *)run:(NSDictionary *)c
{
    ChiakiConnectInfo info = {};
    info.ps5 = [c[@"ps5"] boolValue];
    info.auto_regist = [c[@"autoPair"] boolValue];
    info.host = [c[@"address"] UTF8String];
    info.video_profile_auto_downgrade = true;
    info.enable_idr_on_fec_failure = [c[@"idr"] boolValue];
    info.packet_loss_max = [c[@"maxLoss"] doubleValue];
    chiaki_connect_video_profile_preset(&info.video_profile,(ChiakiVideoResolutionPreset)[c[@"preset"] intValue],
        (ChiakiVideoFPSPreset)[c[@"fps"] intValue]);
    info.video_profile.codec = [c[@"codec"] intValue] == 1 ? CHIAKI_CODEC_H265 : CHIAKI_CODEC_H264;
    if ([c[@"bitrate"] intValue]) info.video_profile.bitrate = [c[@"bitrate"] intValue];
    NSData *duid = c[@"duid"], *mac = c[@"server_mac"];
    if (duid) {
        NSData *account = c[@"account"];
        if (duid.length != 32 || account.length != 8 || (!info.auto_regist && mac.length != 6))
            return @"Missing account or console identity.";
        memcpy(info.psn_account_id,account.bytes,8);
        auto h = chiaki_holepunch_session_init([c[@"access"] UTF8String],&_log);
        if (!h) return @"Unable to initialize PSN.";
        @synchronized (self) { _hole = h; }
        chiaki_holepunch_session_force_port_guessing(h,[c[@"guess"] boolValue]);
        chiaki_holepunch_session_set_port_guessing_ports(h,[c[@"ports"] intValue]);
        chiaki_holepunch_session_set_port_guessing_socks(h,[c[@"sockets"] intValue]);
        bool failed = _cancel || chiaki_holepunch_upnp_discover(h) || _cancel ||
            chiaki_holepunch_session_create(h) || _cancel || holepunch_session_create_offer(h) || _cancel ||
            chiaki_holepunch_session_start(h,(const uint8_t *)duid.bytes,info.ps5 ?
                CHIAKI_HOLEPUNCH_CONSOLE_TYPE_PS5 : CHIAKI_HOLEPUNCH_CONSOLE_TYPE_PS4) || _cancel ||
            chiaki_holepunch_session_punch_hole(h,CHIAKI_HOLEPUNCH_PORT_TYPE_CTRL);
        @synchronized (self) { _hole = nullptr; }
        if (failed || _cancel) {
            chiaki_holepunch_session_fini(h);
            return @"PSN could not establish the control connection.";
        }
        info.holepunch_session = h;
    } else {
        NSData *key = c[@"rp_regist_key"], *morning = c[@"rp_key"];
        if (!info.host || key.length != sizeof info.regist_key || morning.length != sizeof info.morning)
            return @"Invalid console registration.";
        memcpy(info.regist_key,key.bytes,key.length);
        memcpy(info.morning,morning.bytes,morning.length);
    }
    if (chiaki_session_init(&_session,&info,&_log)) return @"Unable to initialize Remote Play.";
    if (duid && !info.auto_regist) memcpy(_session.expected_server_mac,mac.bytes,6);
    [self wire];
    @synchronized (self) {
        if (!_cancel) _running = !chiaki_session_start(&_session);
    }
    if (_running) chiaki_session_join(&_session);
    @synchronized (self) { _running = false; }
    [_audio stop];
    [_video finish];
    chiaki_opus_decoder_fini(&_decoder);
    chiaki_opus_encoder_fini(&_encoder);
    chiaki_session_fini(&_session);
    return _reason ?: @"Remote Play did not start.";
}
- (void)start:(NSDictionary *)config layer:(CAMetalLayer *)layer event:(APResult)event
{
    _event = event;
    self.volume = [config[@"volume"] intValue];
    _video = [[APVideo alloc] initWithLayer:layer config:config];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0), ^{
        NSString *reason = self->_video ? [self run:config] : @"Metal initialization failed.";
        publish(event,@{@"ended":self->_cancel ? @"Disconnected." : reason});
    });
}
- (void)stop:(BOOL)sleep
{
    if (_discovering) { _discovering = false; chiaki_discovery_service_fini(&_discovery); }
    if (_pairing) { _pairing = false; chiaki_regist_stop(&_registration); chiaki_regist_fini(&_registration); }
    @synchronized (self) {
        if (_cancel.exchange(true)) return;
        if (_hole) chiaki_holepunch_main_thread_cancel(_hole,true);
        if (_running) {
            if (sleep) chiaki_session_goto_bed(&_session);
            chiaki_session_stop(&_session);
        }
    }
}
- (void)unlock:(NSString *)code
{
    @synchronized (self) {
        if (_running && code.length == 4) chiaki_session_set_login_pin(&_session,(const uint8_t *)code.UTF8String,4);
    }
}
- (void)home { @synchronized (self) { if (_running) chiaki_session_go_home(&_session); } }
- (int)volume { return _sound->volume; }
- (void)setVolume:(int)v { _sound->volume = std::clamp(v,0,128); }
- (void)input:(APInput)s
{
    @synchronized (self) {
        if (!_running || _cancel) return;
        _input.buttons = s.buttons;
        _input.left_x = s.lx; _input.left_y = s.ly;
        _input.right_x = s.rx; _input.right_y = s.ry;
        _input.l2_state = s.l2; _input.r2_state = s.r2;
        if (s.touchX >= 0) {
            if (_touch < 0) _touch = chiaki_controller_state_start_touch(&_input,s.touchX,s.touchY);
            else chiaki_controller_state_set_touch_pos(&_input,_touch,s.touchX,s.touchY);
        } else if (_touch >= 0) {
            chiaki_controller_state_stop_touch(&_input,_touch);
            _touch = -1;
        }
        chiaki_session_set_controller_state(&_session,&_input);
    }
}
- (void)microphone:(BOOL)enabled
{
    @synchronized (self) {
        if (!_running || _cancel) return;
        if (enabled && !_connectedMic) _connectedMic = !chiaki_session_connect_microphone(&_session);
        _sending = enabled && _connectedMic;
        chiaki_session_toggle_microphone(&_session,!_sending);
    }
}
- (void)samples:(NSData *)pcm
{
    @synchronized (self) {
        if (_running && !_cancel && _sending && pcm.length == 1920)
            chiaki_opus_encoder_frame((int16_t *)pcm.bytes,&_encoder);
    }
}
- (NSDictionary *)stats
{
    NSMutableDictionary *s = [[_video stats] mutableCopy];
    s[@"audioFrames"] = @(_sound->rendered.load());
    s[@"audible"] = @(_sound->signal.load());
    return s ?: @{};
}
- (NSArray *)records { return [_video records] ?: @[]; }
@end
