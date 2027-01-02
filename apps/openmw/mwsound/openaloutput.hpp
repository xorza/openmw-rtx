#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <vector>

#include <AL/al.h>
#include <AL/alc.h>
#include <AL/alext.h>
#include <glm/vec3.hpp>

#include <components/common/locking/mutex.hpp>
#include <components/vfs/pathutil.hpp>

#include "soundoutput.hpp"

namespace Threads {
class ThreadSystem;
}

namespace MWSound {
class SoundManager;
class SoundBase;
class Sound;
class Stream;

class OpenALOutput : public SoundOutput {
    ALCdevice* mDevice = nullptr;
    ALCcontext* mContext = nullptr;

    struct {
        bool EXT_EFX : 1;
        bool SOFT_HRTF : 1;
    } ALC = { .EXT_EFX = false, .SOFT_HRTF = false };

    struct {
        bool SOFT_source_spatialize : 1;
    } AL = { false };

    using IDDq = std::deque<ALuint>;
    IDDq mFreeSources;

    using SoundVec = std::vector<Sound*>;
    SoundVec mActiveSounds;
    using StreamVec = std::vector<Stream*>;
    StreamVec mActiveStreams;

    glm::vec3 mListenerPos;
    glm::vec3 mListenerVel;
    Environment mListenerEnv = Env_Normal;

    ALuint mWaterFilter = 0;
    ALuint mWaterEffect = 0;
    ALuint mDefaultEffect = 0;
    ALuint mEffectSlot = 0;

    Threads::ThreadSystem& mThreads;

    struct StreamThread;
    std::unique_ptr<StreamThread> mStreamThread;

    std::string mDeviceName;
    std::vector<ALCint> mContextAttributes;
    Mutex mReopenMutex{ "audio device reopening" };

    class DefaultDeviceThread;
    std::unique_ptr<DefaultDeviceThread> mDefaultDeviceThread;

    void initCommon2D(ALuint source, const glm::vec3& pos, ALfloat gain, ALfloat pitch, bool loop, bool useenv);
    void initCommon3D(
        ALuint source,
        const glm::vec3& pos,
        const glm::vec3& vel,
        ALfloat mindist,
        ALfloat maxdist,
        ALfloat gain,
        ALfloat pitch,
        bool loop,
        bool useenv
    );

    void updateCommon(
        ALuint source,
        const glm::vec3& pos,
        const glm::vec3& vel,
        ALfloat maxdist,
        ALfloat gain,
        ALfloat pitch,
        bool useenv
    );

    float getTimeScaledPitch(SoundBase* sound);

    // `noexcept`, as OpenAL's callback type is: nothing may unwind into the library's thread.
    static void eventCallback(
        ALenum eventType,
        ALuint object,
        ALuint param,
        ALsizei length,
        const ALchar* message,
        void* userParam
    ) noexcept;

    void onDisconnect();

public:
    OpenALOutput& operator=(const OpenALOutput& rhs) = delete;
    OpenALOutput(const OpenALOutput& rhs) = delete;
    std::vector<std::string> enumerate() override;
    bool init(const std::string& devname, const std::string& hrtfname, HrtfMode hrtfmode) override;
    void deinit() override;

    std::vector<std::string> enumerateHrtf() override;

    std::pair<Sound_Handle, std::size_t> loadSound(VFS::Path::NormalizedView fname) override;
    std::size_t unloadSound(Sound_Handle data) override;

    bool playSound(Sound* sound, Sound_Handle data, float offset) override;
    bool playSound3D(Sound* sound, Sound_Handle data, float offset) override;
    void finishSound(Sound* sound) override;
    bool isSoundPlaying(Sound* sound) override;
    void updateSound(Sound* sound) override;

    bool streamSound(DecoderPtr decoder, Stream* sound, bool getLoudnessData = false) override;
    bool streamSound3D(DecoderPtr decoder, Stream* sound, bool getLoudnessData) override;
    void finishStream(Stream* sound) override;
    double getStreamDelay(Stream* sound) override;
    float getStreamOffset(Stream* sound) override;
    float getStreamLoudness(Stream* sound) override;
    bool isStreamPlaying(Stream* sound) override;
    void updateStream(Stream* sound) override;

    void startUpdate() override;
    void finishUpdate() override;

    void updateListener(
        const glm::vec3& pos,
        const glm::vec3& atdir,
        const glm::vec3& updir,
        const glm::vec3& vel,
        Environment env
    ) override;

    void pauseSounds(std::int32_t types) override;
    void resumeSounds(std::int32_t types) override;

    void pauseActiveDevice() override;
    void resumeActiveDevice() override;

    OpenALOutput(Threads::ThreadSystem& threads, SoundManager& mgr);
    ~OpenALOutput() override;
};
} // namespace MWSound
