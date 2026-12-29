#pragma once
#include <memory>
#include <string>
#include <vector>
#include "Spectrum.h"

namespace audiolink
{
struct AudioDevice
{
	std::string name;   // empty = the system's default input
	bool output = false;// an output device, captured in loopback (what is being played)
};

// Listens to an audio device on its own thread and turns the sound into spectra.
class AudioCapture
{
public:
	AudioCapture();
	~AudioCapture();
	AudioCapture( const AudioCapture& )            = delete;
	AudioCapture& operator=( const AudioCapture& ) = delete;

	static std::vector< AudioDevice > List();

	void Start( const AudioDevice& device );// restarts if already running
	void Stop();
	// Moves the spectra computed since the last call into `out` (oldest first).
	void Pull( std::vector< SpectrumFrame >& out );
	int SampleRate() const;
	std::string Status() const;// device in use, or why it does not work

	struct Impl;

private:
	std::unique_ptr< Impl > impl;
};

}//End namespace audiolink
