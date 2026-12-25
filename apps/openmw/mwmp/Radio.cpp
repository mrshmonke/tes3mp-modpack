#include "Radio.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

#if defined(_MSC_VER)
    #pragma warning (push)
    #pragma warning (disable : 4244)
#endif
extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
}
#if defined(_MSC_VER)
    #pragma warning (pop)
#endif

namespace mwmp
{
    namespace
    {
        const size_t SECOND = RadioStream::BYTES_PER_SECOND;
        const size_t CAPACITY = SECOND * 10;      // most sound kept ready; older sound is dropped past this
        const size_t START_AT = SECOND * 3 / 2;   // sound gathered before playing starts (and again after running dry)
        const int RETRY_SECONDS = 8;
        const char *PROTOCOLS = "http,https,tcp,tls";

        bool startsWith(const std::string &text, const char *prefix)
        {
            return text.compare(0, std::strlen(prefix), prefix) == 0;
        }

        bool isWebAddress(const std::string &text)
        {
            return startsWith(text, "http://") || startsWith(text, "https://");
        }

        std::string lowerCase(std::string text)
        {
            for (char &c : text)
                if (c >= 'A' && c <= 'Z')
                    c = c - 'A' + 'a';
            return text;
        }

        std::string errorText(int code)
        {
            char text[128] = "";
            av_strerror(code, text, sizeof(text));
            return text;
        }
    }

    struct RadioStream::State
    {
        std::string url;
        std::vector<std::string> addresses;   // url, then any spare addresses tried in turn when one fails
        size_t current = 0;                   // worker thread only
        std::atomic<bool> quit;
        std::atomic<bool> playing;

        std::mutex mutex;            // guards everything below
        std::vector<char> ring;
        size_t head;                 // next byte to hand out
        size_t filled;               // bytes ready
        bool gathering;              // waiting for START_AT bytes before handing any out
        std::string status;

        State() : quit(false), playing(false), ring(CAPACITY), head(0), filled(0), gathering(true) {}

        void say(const std::string &text)
        {
            std::lock_guard<std::mutex> lock(mutex);
            status = text;
        }

        void push(const uint8_t *data, size_t bytes)
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (bytes > CAPACITY)
            {
                data += bytes - CAPACITY;
                bytes = CAPACITY;
            }
            if (filled + bytes > CAPACITY)
            {
                // nobody is listening fast enough (the game is paused, say): let go of the oldest sound
                size_t drop = filled + bytes - CAPACITY;
                drop -= drop % 4;
                if (drop < filled + bytes - CAPACITY)
                    drop += 4;
                drop = std::min(drop, filled);
                head = (head + drop) % CAPACITY;
                filled -= drop;
            }
            size_t tail = (head + filled) % CAPACITY;
            size_t first = std::min(bytes, CAPACITY - tail);
            std::memcpy(&ring[tail], data, first);
            if (bytes > first)
                std::memcpy(&ring[0], data + first, bytes - first);
            filled += bytes;
        }

        static int interrupted(void *self)
        {
            return static_cast<State*>(self)->quit ? 1 : 0;
        }

        AVDictionary *options() const
        {
            AVDictionary *dict = nullptr;
            av_dict_set(&dict, "protocol_whitelist", PROTOCOLS, 0);
            av_dict_set(&dict, "rw_timeout", "15000000", 0);   // microseconds
            av_dict_set(&dict, "user_agent", "MorrowindMultiplayerRadio/1.0", 0);
            return dict;
        }

        // an .m3u or .pls playlist: the first http address in it; anything else: the address itself
        std::string resolve(const std::string &address, int depth = 0)
        {
            std::string path = lowerCase(address.substr(0, address.find('?')));
            bool playlist = path.size() > 4 && (path.compare(path.size() - 4, 4, ".m3u") == 0
                || path.compare(path.size() - 4, 4, ".pls") == 0 || path.compare(path.size() - 5, 5, ".m3u8") == 0);
            if (!playlist || depth > 2)
                return address;

            AVIOInterruptCB callback = { interrupted, this };
            AVDictionary *dict = options();
            AVIOContext *io = nullptr;
            int result = avio_open2(&io, address.c_str(), AVIO_FLAG_READ, &callback, &dict);
            av_dict_free(&dict);
            if (result < 0)
                throw std::runtime_error("playlist " + address + ": " + errorText(result));

            std::string text;
            unsigned char chunk[1024];
            while (text.size() < 16384)
            {
                int got = avio_read(io, chunk, sizeof(chunk));
                if (got <= 0)
                    break;
                text.append(reinterpret_cast<char*>(chunk), got);
            }
            avio_closep(&io);

            size_t at = 0;
            while (at < text.size())
            {
                size_t end = text.find_first_of("\r\n", at);
                if (end == std::string::npos)
                    end = text.size();
                std::string line = text.substr(at, end - at);
                at = end + 1;
                size_t equals = line.find('=');
                if (startsWith(lowerCase(line), "file") && equals != std::string::npos)   // .pls: File1=http://...
                    line = line.substr(equals + 1);
                size_t first = line.find_first_not_of(" \t");
                if (first == std::string::npos)
                    continue;
                line = line.substr(first, line.find_last_not_of(" \t") - first + 1);
                if (isWebAddress(line))
                    return resolve(line, depth + 1);
            }
            throw std::runtime_error("playlist " + address + " names no stream");
        }

        // one connection: returns when it ends or quit is set; throws with the reason if it could not start
        void listen()
        {
            say("connecting to " + addresses[current]);
            std::string address = resolve(addresses[current]);

            AVFormatContext *format = avformat_alloc_context();
            if (!format)
                throw std::runtime_error("out of memory");
            format->interrupt_callback.callback = interrupted;
            format->interrupt_callback.opaque = this;

            AVCodecContext *codecContext = nullptr;
            SwrContext *resampler = nullptr;
            AVPacket *packet = nullptr;
            AVFrame *frame = nullptr;
            uint8_t *converted = nullptr;
            int convertedSamples = 0;
            std::string failure;

            try
            {
                AVDictionary *dict = options();
                int result = avformat_open_input(&format, address.c_str(), nullptr, &dict);   // frees format on failure
                av_dict_free(&dict);
                if (result < 0)
                {
                    format = nullptr;
                    throw std::runtime_error(address + ": " + errorText(result));
                }
                if ((result = avformat_find_stream_info(format, nullptr)) < 0)
                    throw std::runtime_error("no stream details: " + errorText(result));

                int index = av_find_best_stream(format, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
                if (index < 0)
                    throw std::runtime_error("no sound in the stream");
                AVStream *stream = format->streams[index];
                const AVCodec *codec = avcodec_find_decoder(stream->codecpar->codec_id);
                if (!codec)
                    throw std::runtime_error(std::string("no decoder for ") + avcodec_get_name(stream->codecpar->codec_id));
                codecContext = avcodec_alloc_context3(codec);
                avcodec_parameters_to_context(codecContext, stream->codecpar);
                if ((result = avcodec_open2(codecContext, codec, nullptr)) < 0)
                    throw std::runtime_error("decoder: " + errorText(result));

                packet = av_packet_alloc();
                frame = av_frame_alloc();
                say("playing " + address + " (" + codec->name + ")");

                while (!quit)
                {
                    result = av_read_frame(format, packet);
                    if (result < 0)
                    {
                        failure = "stream ended: " + errorText(result);
                        break;
                    }
                    if (packet->stream_index == index && avcodec_send_packet(codecContext, packet) >= 0)
                    {
                        while (avcodec_receive_frame(codecContext, frame) >= 0)
                        {
                            if (!resampler)
                            {
#if LIBAVUTIL_VERSION_INT >= AV_VERSION_INT(57, 28, 100)
                                AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
                                AVChannelLayout source = frame->ch_layout;
                                if (source.order == AV_CHANNEL_ORDER_UNSPEC)
                                    av_channel_layout_default(&source, frame->ch_layout.nb_channels);
                                swr_alloc_set_opts2(&resampler, &stereo, AV_SAMPLE_FMT_S16, SAMPLE_RATE,
                                    &source, static_cast<AVSampleFormat>(frame->format), frame->sample_rate, 0, nullptr);
#else
                                int64_t source = frame->channel_layout ? frame->channel_layout
                                    : av_get_default_channel_layout(frame->channels);
                                resampler = swr_alloc_set_opts(nullptr, AV_CH_LAYOUT_STEREO, AV_SAMPLE_FMT_S16, SAMPLE_RATE,
                                    source, static_cast<AVSampleFormat>(frame->format), frame->sample_rate, 0, nullptr);
#endif
                                if (!resampler || swr_init(resampler) < 0)
                                    throw std::runtime_error("cannot convert the station's sound format");
                            }
                            int wanted = swr_get_out_samples(resampler, frame->nb_samples);
                            if (wanted > convertedSamples)
                            {
                                av_freep(&converted);
                                if (av_samples_alloc(&converted, nullptr, CHANNELS, wanted, AV_SAMPLE_FMT_S16, 0) < 0)
                                    throw std::runtime_error("out of memory");
                                convertedSamples = wanted;
                            }
                            int made = swr_convert(resampler, &converted, convertedSamples,
                                const_cast<const uint8_t**>(frame->extended_data), frame->nb_samples);
                            if (made > 0)
                                push(converted, static_cast<size_t>(made) * CHANNELS * 2);
                            av_frame_unref(frame);
                        }
                    }
                    av_packet_unref(packet);

                    // a file or a server that sends faster than it plays: wait for the listener instead of dropping sound
                    while (!quit)
                    {
                        {
                            std::lock_guard<std::mutex> lock(mutex);
                            if (filled < CAPACITY - SECOND)
                                break;
                        }
                        std::this_thread::sleep_for(std::chrono::milliseconds(20));
                        if (++stalled > 150)   // 3 s without anyone listening: carry on, the oldest sound is let go
                        {
                            stalled = 0;
                            break;
                        }
                    }
                }
            }
            catch (std::exception &e)
            {
                failure = e.what();
            }

            av_freep(&converted);
            av_frame_free(&frame);
            av_packet_free(&packet);
            swr_free(&resampler);
            avcodec_free_context(&codecContext);
            if (format)
                avformat_close_input(&format);
            if (!failure.empty())
                throw std::runtime_error(failure);
        }

        int stalled = 0;

        static void run(std::shared_ptr<State> self)
        {
            avformat_network_init();
            while (!self->quit)
            {
                try
                {
                    self->listen();
                }
                catch (std::exception &e)
                {
                    self->current = (self->current + 1) % self->addresses.size();
                    if (!self->quit && self->current != 0)
                    {
                        self->say(std::string("failed: ") + e.what() + "; trying the next address");
                        std::this_thread::sleep_for(std::chrono::milliseconds(300));
                        continue;
                    }
                    if (!self->quit)
                        self->say(std::string("failed: ") + e.what() + "; trying again in " + std::to_string(RETRY_SECONDS) + " s");
                }
                for (int i = 0; i < RETRY_SECONDS * 10 && !self->quit; ++i)
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
        }
    };

    RadioStream::RadioStream(const std::string &url)
        : mState(std::make_shared<State>())
    {
        // "address|spare address|...": the spares are tried in turn when the one before fails
        mState->url = url;
        size_t at = 0;
        while (at <= url.size())
        {
            size_t end = url.find('|', at);
            if (end == std::string::npos)
                end = url.size();
            if (isWebAddress(url.substr(at, end - at)))
                mState->addresses.push_back(url.substr(at, end - at));
            at = end + 1;
        }
        if (mState->addresses.empty())
        {
            mState->status = "failed: not an http address: " + url;
            return;
        }
        std::thread(State::run, mState).detach();
    }

    RadioStream::~RadioStream()
    {
        mState->quit = true;
    }

    size_t RadioStream::read(char *buffer, size_t bytes)
    {
        State &state = *mState;
        size_t given = 0;
        {
            std::lock_guard<std::mutex> lock(state.mutex);
            if (state.gathering && state.filled >= START_AT)
                state.gathering = false;
            if (!state.gathering)
            {
                given = std::min(bytes, state.filled);
                given -= given % 4;
                size_t first = std::min(given, CAPACITY - state.head);
                std::memcpy(buffer, &state.ring[state.head], first);
                if (given > first)
                    std::memcpy(buffer + first, &state.ring[0], given - first);
                state.head = (state.head + given) % CAPACITY;
                state.filled -= given;
                if (given < bytes)
                    state.gathering = true;   // ran dry: gather again rather than stutter
            }
            state.playing = given > 0;
        }
        if (given < bytes)
            std::memset(buffer + given, 0, bytes - given);
        return bytes;
    }

    bool RadioStream::isPlaying() const
    {
        return mState->playing;
    }

    std::string RadioStream::takeStatus()
    {
        std::lock_guard<std::mutex> lock(mState->mutex);
        std::string text;
        text.swap(mState->status);
        return text;
    }

    const std::string &RadioStream::getUrl() const
    {
        return mState->url;
    }
}
