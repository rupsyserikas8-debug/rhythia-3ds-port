#include "audio.hpp"

#include <3ds.h>
#include <mpg123.h>
#include <tremor/ivorbisfile.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace rhythia3ds {
namespace {

constexpr int kMusicChannel = 0;
constexpr int kSfxChannel = 1;
constexpr int kNumWaveBufs = 2;
constexpr long kFramesPerBuf = 4096;
constexpr int kSfxRate = 22050;
constexpr long kHitFrames = 2205;  // 100 ms
constexpr long kMissFrames = 2646; // 120 ms

// DSP wave buffer data must be 32-byte aligned; unaligned buffers
// are silently never played by the DSP (queue never drains).
s16* allocSamples(size_t count) {
    size_t bytes = count * sizeof(s16);
    size_t rounded = (bytes + 31u) & ~static_cast<size_t>(31u);
    void* p = std::aligned_alloc(32, rounded);
    return static_cast<s16*>(p);
}

std::string lowerCopy(const std::string& s) {
    std::string out = s;
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

bool hasSuffix(const std::string& s, const char* suffix) {
    size_t n = std::strlen(suffix);
    return s.size() >= n && s.compare(s.size() - n, n, suffix) == 0;
}

// ---------------------------------------------------------------------------
// Decoders. readPcm() returns frames (per-channel) decoded into out,
// which must hold frames*channels() samples worst case; we always
// request kFramesPerBuf frames and size buffers for 2 channels.
// ---------------------------------------------------------------------------
struct Decoder {
    virtual ~Decoder() = default;
    virtual long rate() const = 0;
    virtual int channels() const = 0;
    virtual long readPcm(s16* out, long frames) = 0;
};

// --- Ogg Vorbis via Tremor (FILE*-backed callbacks) ---
size_t vorbisReadCb(void* ptr, size_t size, size_t nmemb, void* datasource) {
    return std::fread(ptr, size, nmemb, static_cast<FILE*>(datasource));
}
int vorbisSeekCb(void* datasource, ogg_int64_t offset, int whence) {
    return std::fseek(static_cast<FILE*>(datasource), static_cast<long>(offset), whence);
}
int vorbisCloseCb(void* datasource) {
    std::fclose(static_cast<FILE*>(datasource));
    return 0;
}
long vorbisTellCb(void* datasource) {
    return std::ftell(static_cast<FILE*>(datasource));
}

class VorbisDecoder final : public Decoder {
public:
    explicit VorbisDecoder(const std::string& path) : fp_(nullptr), rate_(0), channels_(0) {
        std::memset(&vf_, 0, sizeof(vf_));
        fp_ = std::fopen(path.c_str(), "rb");
        if (!fp_) return;
        ov_callbacks cb;
        cb.read_func = vorbisReadCb;
        cb.seek_func = vorbisSeekCb;
        cb.close_func = vorbisCloseCb;
        cb.tell_func = vorbisTellCb;
        if (ov_open_callbacks(fp_, &vf_, nullptr, 0, cb) != 0) {
            std::fclose(fp_);
            fp_ = nullptr;
            return;
        }
        vorbis_info* info = ov_info(&vf_, 0);
        if (!info || info->rate <= 0 || info->channels < 1 || info->channels > 2) {
            ov_clear(&vf_);
            std::fclose(fp_);
            fp_ = nullptr;
            return;
        }
        rate_ = info->rate;
        channels_ = info->channels;
    }

    ~VorbisDecoder() override {
        if (fp_) {
            ov_clear(&vf_);
            std::fclose(fp_);
        }
    }

    long rate() const override { return rate_; }
    int channels() const override { return channels_; }

    long readPcm(s16* out, long frames) override {
        if (!fp_ || channels_ <= 0) return 0;
        long done = 0;
        while (done < frames) {
            long want = (frames - done) * channels_ * 2;
            int bitstream = 0;
            long got = ov_read(&vf_, reinterpret_cast<char*>(out + done * channels_),
                               static_cast<int>(want), &bitstream);
            if (got <= 0) break;
            done += got / (channels_ * 2);
            if (got < want) break;
        }
        return done;
    }

private:
    FILE* fp_;
    OggVorbis_File vf_;
    long rate_;
    int channels_;
};

// --- MP3 via mpg123 (forced stereo PCM16 output) ---
class Mp3Decoder final : public Decoder {
public:
    explicit Mp3Decoder(const std::string& path) : mh_(nullptr), rate_(0), pendingPos_(0) {
        static bool mpg123Ready = false;
        if (!mpg123Ready) {
            mpg123_init();
            mpg123Ready = true;
        }
        int err = MPG123_OK;
        mh_ = mpg123_new(nullptr, &err);
        if (!mh_) return;
        if (mpg123_open_fixed(mh_, path.c_str(), MPG123_STEREO, MPG123_ENC_SIGNED_16) != MPG123_OK) {
            shutdown();
            return;
        }
        // Probe one chunk so getformat reports a concrete rate.
        std::vector<s16> probe(static_cast<size_t>(kFramesPerBuf) * 2);
        size_t done = 0;
        mpg123_read(mh_, reinterpret_cast<unsigned char*>(probe.data()),
                    probe.size() * sizeof(s16), &done);
        if (done == 0) {
            shutdown();
            return;
        }
        int enc = 0;
        int ch = 0;
        if (mpg123_getformat(mh_, &rate_, &ch, &enc) != MPG123_OK || rate_ <= 0) {
            shutdown();
            return;
        }
        pending_.assign(probe.begin(), probe.begin() + done / sizeof(s16));
    }

    ~Mp3Decoder() override { shutdown(); }

    long rate() const override { return rate_; }
    int channels() const override { return 2; }

    long readPcm(s16* out, long frames) override {
        if (!mh_) return 0;
        long got = 0;
        // Drain the probe chunk first.
        while (got < frames && pendingPos_ < pending_.size()) {
            size_t avail = (pending_.size() - pendingPos_) / 2;
            long take = std::min<long>(frames - got, static_cast<long>(avail));
            std::memcpy(out + got * 2, pending_.data() + pendingPos_,
                        static_cast<size_t>(take) * 2 * sizeof(s16));
            pendingPos_ += static_cast<size_t>(take) * 2;
            got += take;
        }
        if (pendingPos_ >= pending_.size()) {
            pending_.clear();
            pendingPos_ = 0;
        }
        while (got < frames) {
            size_t want = static_cast<size_t>(frames - got) * 2 * sizeof(s16);
            size_t done = 0;
            int ret = mpg123_read(mh_, reinterpret_cast<unsigned char*>(out + got * 2),
                                  want, &done);
            long framesGot = static_cast<long>(done / (2 * sizeof(s16)));
            got += framesGot;
            if (ret == MPG123_DONE || framesGot == 0) break;
        }
        return got;
    }

private:
    void shutdown() {
        if (mh_) {
            mpg123_delete(mh_);
            mh_ = nullptr;
        }
        rate_ = 0;
    }

    mpg123_handle* mh_;
    long rate_;
    std::vector<s16> pending_;
    size_t pendingPos_;
};

// --- WAV (PCM8/PCM16) ---
std::uint16_t readU16LE(const unsigned char* p) {
    return static_cast<std::uint16_t>(p[0] | (p[1] << 8));
}
std::uint32_t readU32LE(const unsigned char* p) {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

class WavDecoder final : public Decoder {
public:
    explicit WavDecoder(const std::string& path)
        : fp_(nullptr), rate_(0), channels_(0), bitsPerSample_(0), dataLeft_(0) {
        fp_ = std::fopen(path.c_str(), "rb");
        if (!fp_) return;
        unsigned char header[12];
        if (std::fread(header, 1, 12, fp_) != 12 ||
            std::memcmp(header, "RIFF", 4) != 0 || std::memcmp(header + 8, "WAVE", 4) != 0) {
            shutdown();
            return;
        }
        bool haveFmt = false;
        while (!std::feof(fp_)) {
            unsigned char chunkHeader[8];
            if (std::fread(chunkHeader, 1, 8, fp_) != 8) break;
            std::uint32_t chunkSize = readU32LE(chunkHeader + 4);
            if (std::memcmp(chunkHeader, "fmt ", 4) == 0) {
                unsigned char fmt[16];
                size_t toRead = std::min<std::uint32_t>(chunkSize, 16);
                if (std::fread(fmt, 1, toRead, fp_) != toRead) break;
                if (toRead < 16) break;
                std::uint16_t format = readU16LE(fmt);
                channels_ = readU16LE(fmt + 2);
                rate_ = static_cast<long>(readU32LE(fmt + 4));
                bitsPerSample_ = readU16LE(fmt + 14);
                haveFmt = (format == 1 && channels_ >= 1 && channels_ <= 2 && rate_ > 0 &&
                           (bitsPerSample_ == 8 || bitsPerSample_ == 16));
                long skip = static_cast<long>(chunkSize) - static_cast<long>(toRead);
                if (skip > 0) std::fseek(fp_, skip, SEEK_CUR);
            } else if (std::memcmp(chunkHeader, "data", 4) == 0) {
                dataLeft_ = chunkSize;
                break;
            } else {
                long skip = static_cast<long>(chunkSize) + (chunkSize & 1u);
                std::fseek(fp_, skip, SEEK_CUR);
                continue;
            }
            if (chunkSize & 1u) std::fseek(fp_, 1, SEEK_CUR);
        }
        if (!haveFmt || dataLeft_ <= 0) shutdown();
    }

    ~WavDecoder() override { shutdown(); }

    long rate() const override { return rate_; }
    int channels() const override { return channels_; }

    long readPcm(s16* out, long frames) override {
        if (!fp_ || channels_ <= 0 || dataLeft_ <= 0) return 0;
        if (bitsPerSample_ == 16) {
            long want = frames * channels_ * 2;
            long avail = static_cast<long>(std::min<long long>(want, dataLeft_));
            size_t got = std::fread(out, 1, static_cast<size_t>(avail), fp_);
            dataLeft_ -= static_cast<long long>(got);
            return static_cast<long>(got) / (channels_ * 2);
        }
        // PCM8: unsigned 8-bit -> signed 16-bit.
        long want = frames * channels_;
        long avail = static_cast<long>(std::min<long long>(want, dataLeft_));
        scratch_.resize(static_cast<size_t>(avail));
        size_t got = std::fread(scratch_.data(), 1, static_cast<size_t>(avail), fp_);
        dataLeft_ -= static_cast<long long>(got);
        for (size_t i = 0; i < got; ++i) {
            out[i] = static_cast<s16>((static_cast<int>(scratch_[i]) - 128) << 8);
        }
        return static_cast<long>(got) / channels_;
    }

private:
    void shutdown() {
        if (fp_) {
            std::fclose(fp_);
            fp_ = nullptr;
        }
        rate_ = 0;
    }

    FILE* fp_;
    long rate_;
    int channels_;
    std::uint16_t bitsPerSample_;
    long long dataLeft_;
    std::vector<unsigned char> scratch_;
};

std::unique_ptr<Decoder> makeDecoder(const std::string& path) {
    // Sniff the container magic first; extension is only a fallback hint.
    int kind = 0; // 1=vorbis 2=mp3 3=wav
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
        unsigned char magic[4] = {0, 0, 0, 0};
        size_t got = std::fread(magic, 1, 4, f);
        std::fclose(f);
        if (got >= 4 && std::memcmp(magic, "OggS", 4) == 0) {
            kind = 1;
        } else if (got >= 4 && std::memcmp(magic, "RIFF", 4) == 0) {
            kind = 3;
        } else if (got >= 3 && std::memcmp(magic, "ID3", 3) == 0) {
            kind = 2;
        } else if (got >= 2 && magic[0] == 0xFF && (magic[1] & 0xE0) == 0xE0) {
            kind = 2;
        }
    }
    if (kind == 0) {
        std::string lower = lowerCopy(path);
        if (hasSuffix(lower, ".ogg") || hasSuffix(lower, ".oga")) kind = 1;
        else if (hasSuffix(lower, ".mp3")) kind = 2;
        else if (hasSuffix(lower, ".wav")) kind = 3;
    }

    std::unique_ptr<Decoder> decoder;
    if (kind == 1) decoder.reset(new VorbisDecoder(path));
    else if (kind == 2) decoder.reset(new Mp3Decoder(path));
    else if (kind == 3) decoder.reset(new WavDecoder(path));
    if (decoder && decoder->rate() > 0 && decoder->channels() >= 1 && decoder->channels() <= 2) {
        return decoder;
    }
    return nullptr;
}

// ---------------------------------------------------------------------------
// Music player implementation
// ---------------------------------------------------------------------------
struct MusicImpl {
    Decoder* decoder = nullptr;
    Thread thread = nullptr;
    ndspWaveBuf bufs[kNumWaveBufs];
    s16* data[kNumWaveBufs] = {nullptr, nullptr};
    // Wall-clock time (ms) when each buffer was queued (diagnostics).
    u64 queuedAtMs[kNumWaveBufs] = {0, 0};
    u16 seqs[kNumWaveBufs] = {0, 0};
    volatile bool stopFlag = false;
    volatile bool pauseFlag = false;
    volatile bool beginFlag = false;
    volatile bool eofFlag = false;
    volatile long heartbeat = 0;
    volatile int stage = 0; // 1=deadline wait 2=reading 3=adding 4=queued 5=wait-begin 6=paused
    volatile long lastGot = -1;
    volatile long readCalls = 0;
    volatile long addCalls = 0;
    volatile long chunkCount = 0;
    std::atomic<unsigned long> queuedFrames{0};
    long rate = 0;
    int channels = 0;
    std::string status;
};

void musicThreadMain(void* arg) {
    MusicImpl* im = static_cast<MusicImpl*>(arg);

    auto chunkDurationMs = [&](long frames) -> u64 {
        if (im->rate <= 0) return 93;
        return static_cast<u64>(frames) * 1000ULL / static_cast<u64>(im->rate);
    };
    auto decodeInto = [&](int idx) -> long {
        im->stage = 2;
        ++im->readCalls;
        long got = im->decoder ? im->decoder->readPcm(im->data[idx], kFramesPerBuf) : 0;
        im->lastGot = got;
        if (got <= 0) return 0;
        ndspWaveBuf& buf = im->bufs[idx];
        buf.data_pcm16 = im->data[idx];
        buf.nsamples = static_cast<u32>(got * im->channels);
        buf.looping = false;
        buf.status = NDSP_WBUF_FREE;
        DSP_FlushDataCache(im->data[idx], buf.nsamples * sizeof(s16));
        return got;
    };
    auto queueChunk = [&](int idx) {
        ndspWaveBuf& buf = im->bufs[idx];
        im->stage = 3;
        ++im->addCalls;
        // Exactly one buffer is queued at a time: Clear first so the
        // channel queue never fills up. (ndspChnWaveBufAdd blocks once
        // several buffers are pending on stacks whose DSP completion
        // signaling never fires, e.g. Azahar HLE: dspFrames stays 0.)
        ndspChnWaveBufClear(kMusicChannel);
        ndspChnWaveBufAdd(kMusicChannel, &buf);
        im->seqs[idx] = buf.sequence_id;
        im->queuedAtMs[idx] = osGetTime();
        im->stage = 4;
        ++im->chunkCount;
    };

    // Pre-decode the first chunk during the approach lead-in, then
    // hold it until the caller signals song-time zero via begin().
    long firstGot = decodeInto(0);
    if (firstGot <= 0) {
        im->eofFlag = true;
        threadExit(0);
    }
    im->queuedFrames.fetch_add(static_cast<unsigned long>(firstGot));
    im->stage = 5;
    while (!im->stopFlag && !im->beginFlag) {
        ++im->heartbeat;
        svcSleepThread(5LL * 1000 * 1000);
    }
    if (im->stopFlag) threadExit(0);

    int cur = 0;
    queueChunk(cur);
    u64 nextDeadline = osGetTime() + chunkDurationMs(firstGot);
    bool pausedByThread = false;
    u64 pauseStartMs = 0;

    while (!im->stopFlag) {
        ++im->heartbeat;
        if (im->pauseFlag) {
            im->stage = 6;
            if (!pausedByThread) {
                pausedByThread = true;
                pauseStartMs = osGetTime();
            }
            svcSleepThread(5LL * 1000 * 1000);
            continue;
        }
        if (pausedByThread) {
            pausedByThread = false;
            nextDeadline += osGetTime() - pauseStartMs;
        }
        u64 now = osGetTime();
        if (now < nextDeadline) {
            im->stage = 1;
            svcSleepThread(2LL * 1000 * 1000);
            continue;
        }
        int nextIdx = 1 - cur;
        long got = decodeInto(nextIdx);
        if (got <= 0) {
            im->eofFlag = true;
            break;
        }
        im->queuedFrames.fetch_add(static_cast<unsigned long>(got));
        queueChunk(nextIdx);
        cur = nextIdx;
        nextDeadline += chunkDurationMs(got);
        if (nextDeadline < now) nextDeadline = now + chunkDurationMs(got);
    }
    threadExit(0);
}

MusicImpl* implOf(void* p) { return static_cast<MusicImpl*>(p); }
const MusicImpl* implOf(const void* p) { return static_cast<const MusicImpl*>(p); }

void stopImpl(MusicImpl* im) {
    if (!im) return;
    im->stopFlag = true;
    ndspChnWaveBufClear(kMusicChannel);
    ndspChnSetPaused(kMusicChannel, false);
    if (im->thread) {
        threadJoin(im->thread, 5000000000ULL);
        threadFree(im->thread);
        im->thread = nullptr;
    }
    delete im->decoder;
    im->decoder = nullptr;
    std::memset(im->bufs, 0, sizeof(im->bufs));
    std::memset(im->queuedAtMs, 0, sizeof(im->queuedAtMs));
    std::memset(im->seqs, 0, sizeof(im->seqs));
    im->queuedFrames.store(0);
    im->heartbeat = 0;
    im->stage = 0;
    im->lastGot = -1;
    im->readCalls = 0;
    im->addCalls = 0;
    im->pauseFlag = false;
    im->eofFlag = false;
    im->rate = 0;
    im->channels = 0;
}

// ---------------------------------------------------------------------------
// SFX implementation
// ---------------------------------------------------------------------------
struct SfxState {
    bool initialized = false;
    bool hitEnabled = true;
    bool missEnabled = true;
    float hitVolume = 0.5f;
    float missVolume = 0.5f;
    ndspWaveBuf hitBuf;
    ndspWaveBuf missBuf;
    s16* hitData = nullptr;
    s16* missData = nullptr;
};

SfxState g_sfx;

void generateTone(s16* out, long frames, double freqHz, double decayTauMs, double harmonicBoost) {
    double tauSec = decayTauMs / 1000.0;
    for (long i = 0; i < frames; ++i) {
        double t = static_cast<double>(i) / kSfxRate;
        double env = std::exp(-t / tauSec);
        double phase = 2.0 * 3.141592653589793 * freqHz * t;
        double v = std::sin(phase) + harmonicBoost * std::sin(3.0 * phase);
        v /= (1.0 + harmonicBoost);
        long sample = static_cast<long>(v * env * 28000.0);
        out[i] = static_cast<s16>(std::max(-32767L, std::min(32767L, sample)));
    }
}

void triggerSfx(ndspWaveBuf& buf, s16* data, long frames, float volume) {
    float clamped = std::max(0.0f, std::min(1.0f, volume));
    float mix[12] = {0};
    mix[0] = clamped;
    mix[1] = clamped;
    ndspChnSetMix(kSfxChannel, mix);
    ndspChnWaveBufClear(kSfxChannel);
    buf.data_pcm16 = data;
    buf.nsamples = static_cast<u32>(frames);
    buf.looping = false;
    buf.status = NDSP_WBUF_FREE;
    ndspChnWaveBufAdd(kSfxChannel, &buf);
}

} // namespace

MusicPlayer::MusicPlayer() : impl_(new MusicImpl()), started_(false) {
    MusicImpl* im = implOf(impl_);
    std::memset(im->bufs, 0, sizeof(im->bufs));
    im->status = "idle";
}

MusicPlayer::~MusicPlayer() {
    MusicImpl* im = implOf(impl_);
    if (im) {
        const_cast<MusicPlayer*>(this)->stop();
        for (int i = 0; i < kNumWaveBufs; ++i) std::free(im->data[i]);
        delete im;
    }
}

bool MusicPlayer::start(const std::string& path) {
    MusicImpl* im = implOf(impl_);
    if (started_) stop();

    std::unique_ptr<Decoder> decoder = makeDecoder(path);
    if (!decoder) {
        im->status = "open failed: " + path;
        started_ = false;
        return false;
    }
    im->decoder = decoder.release();
    im->rate = im->decoder->rate();
    im->channels = im->decoder->channels();

    // Wave buffers are sized for stereo always; nsamples accounts
    // for the actual channel count of this stream.
    for (int i = 0; i < kNumWaveBufs; ++i) {
        if (!im->data[i]) im->data[i] = allocSamples(static_cast<size_t>(kFramesPerBuf) * 2);
        if (!im->data[i]) {
            im->status = "buffer alloc failed: " + path;
            delete im->decoder;
            im->decoder = nullptr;
            im->rate = 0;
            im->channels = 0;
            started_ = false;
            return false;
        }
    }
    std::memset(im->bufs, 0, sizeof(im->bufs));
    std::memset(im->queuedAtMs, 0, sizeof(im->queuedAtMs));
    std::memset(im->seqs, 0, sizeof(im->seqs));
    im->queuedFrames.store(0);
    im->heartbeat = 0;
    im->stage = 0;
    im->lastGot = -1;
    im->readCalls = 0;
    im->addCalls = 0;
    im->chunkCount = 0;
    im->stopFlag = false;
    im->pauseFlag = false;
    im->beginFlag = false;
    im->eofFlag = false;

    ndspChnReset(kMusicChannel);
    ndspChnSetRate(kMusicChannel, static_cast<float>(im->rate));
    ndspChnSetFormat(kMusicChannel, im->channels == 2 ? NDSP_FORMAT_STEREO_PCM16
                                                      : NDSP_FORMAT_MONO_PCM16);
    ndspChnSetInterp(kMusicChannel, NDSP_INTERP_LINEAR);
    float mix[12] = {0};
    mix[0] = 1.0f;
    mix[1] = 1.0f;
    ndspChnSetMix(kMusicChannel, mix);
    ndspChnSetPaused(kMusicChannel, false);

    im->thread = threadCreate(musicThreadMain, im, 64 * 1024, 0x32, 0, false);
    if (!im->thread) {
        im->status = "thread create failed: " + path;
        delete im->decoder;
        im->decoder = nullptr;
        im->rate = 0;
        im->channels = 0;
        started_ = false;
        return false;
    }
    char buf[128];
    std::snprintf(buf, sizeof(buf), "streaming rate=%ld ch=%d %s", im->rate, im->channels,
                  path.c_str());
    im->status = buf;
    started_ = true;
    return true;
}

void MusicPlayer::stop() {
    if (!started_ && !implOf(impl_)->thread) return;
    stopImpl(implOf(impl_));
    started_ = false;
    implOf(impl_)->status = "stopped";
}

void MusicPlayer::setPaused(bool paused) {
    if (!started_) return;
    implOf(impl_)->pauseFlag = paused;
    ndspChnSetPaused(kMusicChannel, paused);
}

void MusicPlayer::begin() {
    if (!started_) return;
    implOf(impl_)->beginFlag = true;
}

bool MusicPlayer::started() const { return started_; }

bool MusicPlayer::playing() const {
    return started_ && ndspChnIsPlaying(kMusicChannel);
}

bool MusicPlayer::eof() const { return implOf(impl_)->eofFlag; }

double MusicPlayer::positionMs() const {
    const MusicImpl* im = implOf(impl_);
    if (!started_ || im->rate <= 0) return 0.0;
    // Decoded-stream position (end of the latest queued chunk). The
    // NDSP sample position is not used: it stays 0 on stacks without
    // DSP completion signaling (observed in Azahar HLE).
    return static_cast<double>(im->queuedFrames.load()) * 1000.0 /
           static_cast<double>(im->rate);
}

unsigned long MusicPlayer::queuedFrames() const {
    return implOf(impl_)->queuedFrames.load();
}

unsigned long MusicPlayer::samplePosFrames() const {
    if (!started_) return 0;
    return static_cast<unsigned long>(ndspChnGetSamplePos(kMusicChannel));
}

long MusicPlayer::rate() const { return implOf(impl_)->rate; }

int MusicPlayer::bufferStatus(int index) const {
    if (index < 0 || index >= kNumWaveBufs) return -1;
    return implOf(impl_)->bufs[index].status;
}

unsigned MusicPlayer::bufferSeq(int index) const {
    if (index < 0 || index >= kNumWaveBufs) return 0;
    return implOf(impl_)->seqs[index];
}

unsigned MusicPlayer::waveSeq() const {
    if (!started_) return 0;
    return ndspChnGetWaveBufSeq(kMusicChannel);
}

std::string MusicPlayer::threadDiag() const {
    const MusicImpl* im = implOf(impl_);
    char buf[160];
    std::snprintf(buf, sizeof(buf),
                  "hb=%ld stage=%d readCalls=%ld addCalls=%ld chunks=%ld lastGot=%ld stop=%d pause=%d begin=%d",
                  im->heartbeat, im->stage, im->readCalls, im->addCalls, im->chunkCount,
                  im->lastGot, im->stopFlag ? 1 : 0, im->pauseFlag ? 1 : 0,
                  im->beginFlag ? 1 : 0);
    return buf;
}

std::string MusicPlayer::statusText() const { return implOf(impl_)->status; }

// ---------------------------------------------------------------------------
// SFX public API
// ---------------------------------------------------------------------------
void sfxInit() {
    if (g_sfx.initialized) return;
    g_sfx.hitData = allocSamples(kHitFrames);
    g_sfx.missData = allocSamples(kMissFrames);
    generateTone(g_sfx.hitData, kHitFrames, 990.0, 30.0, 0.0);
    generateTone(g_sfx.missData, kMissFrames, 150.0, 45.0, 0.3);
    DSP_FlushDataCache(g_sfx.hitData, kHitFrames * sizeof(s16));
    DSP_FlushDataCache(g_sfx.missData, kMissFrames * sizeof(s16));
    std::memset(&g_sfx.hitBuf, 0, sizeof(g_sfx.hitBuf));
    std::memset(&g_sfx.missBuf, 0, sizeof(g_sfx.missBuf));

    ndspChnReset(kSfxChannel);
    ndspChnSetRate(kSfxChannel, static_cast<float>(kSfxRate));
    ndspChnSetFormat(kSfxChannel, NDSP_FORMAT_MONO_PCM16);
    ndspChnSetInterp(kSfxChannel, NDSP_INTERP_LINEAR);
    ndspChnSetPaused(kSfxChannel, false);
    g_sfx.initialized = true;
}

void sfxConfigure(bool hitEnabled, bool missEnabled, float hitVolume, float missVolume) {
    g_sfx.hitEnabled = hitEnabled;
    g_sfx.missEnabled = missEnabled;
    g_sfx.hitVolume = std::max(0.0f, std::min(1.0f, hitVolume));
    g_sfx.missVolume = std::max(0.0f, std::min(1.0f, missVolume));
}

void playHitSfx() {
    if (!g_sfx.initialized || !g_sfx.hitEnabled) return;
    triggerSfx(g_sfx.hitBuf, g_sfx.hitData, kHitFrames, g_sfx.hitVolume);
}

void playMissSfx() {
    if (!g_sfx.initialized || !g_sfx.missEnabled) return;
    triggerSfx(g_sfx.missBuf, g_sfx.missData, kMissFrames, g_sfx.missVolume);
}

} // namespace rhythia3ds
