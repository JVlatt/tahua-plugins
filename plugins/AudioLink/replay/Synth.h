#pragma once
// Synthetic psytrance sound, to test the whole chain (kick detector, FFT, analysis) offline.
// One 192-beat loop:
//   beats   0- 15 soft kick (half the level) + rolling bass + offbeat hats (intro)
//   beats  16- 79 full kick
//   beats  80-111 breakdown (pad only)
//   beats 112-159 full kick: the drop
//   beats 160-175 muffled kick (no click, quieter) under the same groove
//   beats 176-191 full kick
#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

struct Synth
{
	float bpm        = 145.0f;
	float sampleRate = 48000.0f;
	std::mt19937 rng{ 7 };

	static int LoopBeat( double t, float bpm ) { return (int)std::fmod( std::floor( t * bpm / 60.0 ), 192.0 ); }
	bool KickPlaying( double t ) const
	{
		const int beat = LoopBeat( t, bpm );
		return beat < 80 || beat >= 112;
	}
	// Expected force of the kick at time t (1 = full), and whether it is muffled.
	float KickLevel( double t ) const
	{
		const int beat = LoopBeat( t, bpm );
		return beat < 16 ? 0.5f : ( beat >= 160 && beat < 176 ) ? 0.7f : 1.0f;
	}
	bool KickMuffled( double t ) const
	{
		const int beat = LoopBeat( t, bpm );
		return beat >= 160 && beat < 176;
	}

	// Appends `count` samples starting at sample index `first`.
	void Render( long long first, int count, std::vector< float >& out )
	{
		const double pi     = 3.14159265358979323846;
		const double period = 60.0 / bpm;
		std::uniform_real_distribution< float > noise( -1.0f, 1.0f );
		for( int i = 0; i < count; ++i )
		{
			const double t = ( first + i ) / (double)sampleRate;
			float s        = 0.0f;
			if( KickPlaying( t ) )
			{
				// Kick: pitch drop from 200 Hz to 50 Hz, a body in the sub, a click on top.
				const double k   = std::fmod( t, period );
				const double ph  = 2.0 * pi * ( 50.0 * k + 150.0 * 0.012 * ( 1.0 - std::exp( -k / 0.012 ) ) );
				const float body = (float)( std::sin( ph ) * std::exp( -k / 0.12 ) );
				const float click = KickMuffled( t ) ? 0.0f : noise( rng ) * (float)std::exp( -k / 0.003 ) * 0.4f;
				s += KickLevel( t ) * ( 0.8f * body + click );
				// Rolling bass: the three sixteenths after the kick, softer attack, no click.
				const double q = std::fmod( t, period / 4.0 );
				if( k >= period / 4.0 )
					s += 0.3f * (float)( std::sin( 2.0 * pi * 65.0 * q ) * std::min( 1.0, q / 0.004 ) * std::exp( -q / 0.06 ) );
				// Offbeat open hat.
				const double h = std::fmod( t + period / 2.0, period );
				s += 0.08f * noise( rng ) * (float)std::exp( -h / 0.04 );
			}
			else// pad
				s += 0.05f * (float)( std::sin( 2.0 * pi * 440.0 * t ) + std::sin( 2.0 * pi * 554.0 * t ) );
			s += 0.02f * (float)std::sin( 2.0 * pi * 880.0 * t );// lead, always there
			out.push_back( s );
		}
	}
};
