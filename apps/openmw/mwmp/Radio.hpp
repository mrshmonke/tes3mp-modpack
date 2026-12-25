#ifndef OPENMW_MWMP_RADIO_HPP
#define OPENMW_MWMP_RADIO_HPP

#include <cstddef>
#include <memory>
#include <string>

namespace mwmp
{
    /*
        An internet radio station, for the custom client's "mm radio".

        A worker thread connects to the address (http or https; an .m3u or .pls playlist is followed to the stream it
        names), decodes whatever the station sends and keeps a few seconds of 44.1 kHz stereo 16 bit sound ready.
        Nothing here ever blocks the caller: read() hands out what is ready and fills the rest with silence, so the
        game's stream thread and the frame loop never wait on the network. A lost connection is retried by the worker.

        Only FFmpeg and the standard library are used, so tests/radio_test.cpp can build this file on its own.
    */
    class RadioStream
    {
    public:
        static const int SAMPLE_RATE = 44100;
        static const int CHANNELS = 2;
        static const int BYTES_PER_SECOND = SAMPLE_RATE * CHANNELS * 2;

        // starts connecting at once; url may be several addresses joined with | (the later ones are spares)
        explicit RadioStream(const std::string &url);
        // tells the worker to stop; it ends by itself and is never waited for
        ~RadioStream();

        // always fills the whole buffer: sound if there is some, silence otherwise
        size_t read(char *buffer, size_t bytes);

        // true while sound from the station is coming out of read()
        bool isPlaying() const;

        // one line for the log, e.g. "connecting", "playing http://... (mp3)", "failed: ..."; empty if nothing new
        std::string takeStatus();

        const std::string &getUrl() const;

        struct State;

    private:
        RadioStream(const RadioStream &);
        RadioStream &operator=(const RadioStream &);

        std::shared_ptr<State> mState;
    };
}

#endif
