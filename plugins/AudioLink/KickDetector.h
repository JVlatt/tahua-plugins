#pragma once
#include <vector>

namespace audiolink
{
// One attack in the low end, measured on the sound itself (not on the FFT).
struct KickHit
{
	double time; // start of the attack, to the sample
	float attack;// dB the low end jumped over its level just before: the attack's strength
	float sub;   // peak level, dB full scale, 40-90 Hz: the body of the kick
	float punch; // peak level, 90-200 Hz: the start of the pitch drop
	float click; // peak level, 2-5 kHz: the click, the first thing a muffled kick loses
};

// Psytrance kick: a click, a pitch drop from ~200 Hz and a body in the sub, all at once.
// Filters split the sound in those three bands; a fast envelope against a slow one finds
// the attacks to about a millisecond, then each band's peak is measured over 20 ms.
class KickDetector
{
public:
	// `lastTime`: time of samples[count - 1]. Finished hits are appended to `out`.
	void Push( const float* samples, int count, double lastTime, int sampleRate, std::vector< KickHit >& out );

	float onsetRatio = 1.25f;// the low end jumps this much (1.9 dB) over its recent level: an attack
	float rearmRatio = 1.08f;// ... and must fall back under this before the next one

private:
	struct Biquad
	{
		float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
		float x1 = 0, x2 = 0, y1 = 0, y2 = 0;
		float Run( float x );
	};
	struct Envelope
	{
		float value = 0.0f;
		float Run( float x, float attack, float release );
	};
	void Setup( int sampleRate );

	int rate = 0;
	Biquad subFilter, punchFilter, clickLow, clickHigh;
	Envelope subFast, punchFast, clickFast, lowSlow;
	float attackCoef = 0, releaseCoef = 0, slowAttack = 0, slowRelease = 0;

	bool armed       = true;
	int sinceOnset   = 1 << 30;// samples since the last attack started
	int measuring    = -1;     // samples left in the peak measurement, -1 when idle
	KickHit pending  = {};
	float baseline   = 0.0f;   // slow low-end level just before the attack
	float lowPeak = 0.0f, subPeak = 0.0f, punchPeak = 0.0f, clickPeak = 0.0f;
};

}//End namespace audiolink
