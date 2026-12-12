#pragma once

#include <string>

namespace rhythia3ds {

// Streaming music player backed by NDSP channel 0.
// Decoding (Vorbis/MP3/WAV) runs on a worker thread feeding four
// wave buffers to the DSP. Reliably supports 1-2 channel PCM16 at
// whatever sample rate the file declares.
class MusicPlayer {
public:
    MusicPlayer();
    ~MusicPlayer();

    MusicPlayer(const MusicPlayer&) = delete;
    MusicPlayer& operator=(const MusicPlayer&) = delete;

    // Opens and starts streaming the given file. Safe to call again
    // after stop() (previous stream is torn down first).
    bool start(const std::string& path);
    void stop();
    // Releases the pre-decoded first chunk (call at song-time zero).
    void begin();
    void setPaused(bool paused);

    bool started() const;
    bool playing() const;
    bool eof() const;

    // Decoded-stream position (end of latest queued chunk), in ms.
    double positionMs() const;
    unsigned long queuedFrames() const;
    unsigned long samplePosFrames() const;
    int bufferStatus(int index) const;
    unsigned bufferSeq(int index) const;
    unsigned waveSeq() const;
    std::string threadDiag() const;
    long rate() const;
    std::string statusText() const;

private:
    void* impl_;
    bool started_;
};

// Synthesized hit/miss sounds on NDSP channel 1.
void sfxInit();
void sfxConfigure(bool hitEnabled, bool missEnabled, float hitVolume, float missVolume);
void playHitSfx();
void playMissSfx();

} // namespace rhythia3ds
