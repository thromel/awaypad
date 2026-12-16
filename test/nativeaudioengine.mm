// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#import "../macos/AudioSource.h"
#include <cmath>

// Exercise the production source node and Apple mixer without opening an
// output device. No console, network access, microphone, or audio recording.
int main()
{
    @autoreleasepool {
        AVAudioEngine *engine = [AVAudioEngine new];
        auto sound = std::make_shared<AudioQueue>();
        sound->configure(2,48000);
        AVAudioFormat *format = [[AVAudioFormat alloc] initStandardFormatWithSampleRate:48000 channels:2];
        NSError *error = nil;
        if (![engine enableManualRenderingMode:AVAudioEngineManualRenderingModeOffline
                format:format maximumFrameCount:512 error:&error] ||
            !attachSound(engine,sound,2,48000) || ![engine startAndReturnError:&error]) return 1;
        AVAudioPCMBuffer *out = [[AVAudioPCMBuffer alloc] initWithPCMFormat:format frameCapacity:512];
        int16_t block[960];
        for (int i=0;i<480;i++) {
            block[2*i] = 10000*std::sin(i*2*M_PI/48);
            block[2*i+1] = -block[2*i];
        }
        unsigned nonzero = 0;
        for (int t=0;t<2000;t+=5) {
            if (t%10 == 0 && t != 500) sound->append(block,480);
            if (t == 510) sound->append(block,480);
            if ([engine renderOffline:240 toBuffer:out error:&error] != AVAudioEngineManualRenderingStatusSuccess) return 2;
            for (unsigned i=0;i<out.frameLength;i++) {
                float l = out.floatChannelData[0][i], r = out.floatChannelData[1][i];
                if (!std::isfinite(l) || !std::isfinite(r) || std::abs(l+r) > 0.0001) return 3;
                if (std::abs(l)>0.01) nonzero++;
            }
        }
        [engine stop];
        printf("Offline Core Audio: %u nonzero stereo frames, %llu underruns\n", nonzero,sound->underruns.load());
        return nonzero < 88000 || sound->underruns != 0;
    }
}
