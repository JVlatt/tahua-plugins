#pragma once
#include <vector>
#include "KickDetector.h"

namespace audiolink
{
// One magnitude spectrum, linear, 1.0 = a full-scale sine, with what came with it.
struct SpectrumFrame
{
	double time;// seconds (Now() clock) of the last sample in the window
	std::vector< float > magnitudes;
	std::vector< float > samples;// the HOP mono samples new in this frame (empty when replaying spectra)
	std::vector< KickHit > kicks;// low-end attacks found on the samples
	bool hasKicks = false;       // kicks comes from the sound; false: only the spectrum is known
};

double Now();// seconds on the steady clock shared by the capture and the plugin

// Turns a mono sample stream into overlapping FFT frames, and finds the kicks on the way.
class SpectrumBuilder
{
public:
	static constexpr int SIZE = 2048;// window: 43 ms at 48 kHz
	static constexpr int HOP  = 512; // one spectrum every 10.7 ms at 48 kHz

	// `lastTime`: time of the last sample of the block. New spectra are appended to `out`.
	void Push( const float* samples, int count, double lastTime, int sampleRate, std::vector< SpectrumFrame >& out );
	KickDetector kickDetector;

private:
	void Transform( std::vector< float >& magnitudes );

	std::vector< float > ring = std::vector< float >( SIZE, 0.0f );
	int write      = 0;// next index in ring
	int sinceFrame = 0;// samples pushed since the last spectrum
	std::vector< float > window;
	std::vector< float > re, im;
	std::vector< KickHit > hits;  // found, not yet handed with a frame
	std::vector< float > hopSamples;
};

}//End namespace audiolink
