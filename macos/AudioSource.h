// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#pragma once
#import <AVFoundation/AVFoundation.h>
#include <memory>
#include "AudioQueue.h"

inline bool attachSound(AVAudioEngine *engine, std::shared_ptr<AudioQueue> sound,
                        unsigned channels, unsigned rate)
{
    AVAudioFormat *format = [[AVAudioFormat alloc] initStandardFormatWithSampleRate:rate channels:channels];
    AVAudioSourceNode *node = [[AVAudioSourceNode alloc] initWithFormat:format
        renderBlock:^OSStatus(BOOL *, const AudioTimeStamp *, AVAudioFrameCount n, AudioBufferList *out) {
            if (out->mNumberBuffers != channels) return kAudio_ParamError;
            sound->play(n,(float *)out->mBuffers[0].mData,channels == 2 ? (float *)out->mBuffers[1].mData : nullptr);
            return noErr;
        }];
    [engine attachNode:node];
    NSError *err = nil;
#if __MAC_OS_X_VERSION_MAX_ALLOWED >= 270000
    if (@available(macOS 27, *)) {
        if (![engine connect:node to:engine.mainMixerNode format:format error:&err]) {
            return false;
        }
    } else
#endif
    {
        [engine connect:node to:engine.mainMixerNode format:format];
    }
    return true;
}
