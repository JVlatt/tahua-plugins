#include "Spectrum.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

namespace audiolink
{
double Now()
{
	return std::chrono::duration< double >( std::chrono::steady_clock::now().time_since_epoch() ).count();
}

void SpectrumBuilder::Push( const float* samples, int count, double lastTime, int sampleRate, std::vector< SpectrumFrame >& out )
{
	kickDetector.Push( samples, count, lastTime, sampleRate, hits );
	for( int i = 0; i < count; ++i )
	{
		ring[ write ] = samples[ i ];
		write         = ( write + 1 ) % SIZE;
		hopSamples.push_back( samples[ i ] );
		if( ++sinceFrame < HOP )
			continue;
		sinceFrame = 0;
		SpectrumFrame frame;
		frame.time = lastTime - (double)( count - 1 - i ) / sampleRate;
		Transform( frame.magnitudes );
		frame.samples.swap( hopSamples );
		hopSamples.clear();
		frame.hasKicks = true;
		// Kicks that started up to this frame go with it; later ones wait for the next.
		auto later = std::stable_partition( hits.begin(), hits.end(), [ & ]( const KickHit& h ) { return h.time <= frame.time; } );
		frame.kicks.assign( hits.begin(), later );
		hits.erase( hits.begin(), later );
		out.push_back( std::move( frame ) );
	}
}

// Hann window + radix-2 FFT of the last SIZE samples.
void SpectrumBuilder::Transform( std::vector< float >& magnitudes )
{
	const double pi = 3.14159265358979323846;
	if( window.empty() )
	{
		window.resize( SIZE );
		for( int i = 0; i < SIZE; ++i )
			window[ i ] = (float)( 0.5 - 0.5 * std::cos( 2.0 * pi * i / ( SIZE - 1 ) ) );
	}
	re.assign( SIZE, 0.0f );
	im.assign( SIZE, 0.0f );
	for( int i = 0; i < SIZE; ++i )
		re[ i ] = ring[ ( write + i ) % SIZE ] * window[ i ];// oldest sample first

	for( int i = 1, j = 0; i < SIZE; ++i )// bit-reversal permutation
	{
		int bit = SIZE >> 1;
		for( ; j & bit; bit >>= 1 )
			j ^= bit;
		j ^= bit;
		if( i < j )
			std::swap( re[ i ], re[ j ] );
	}
	for( int length = 2; length <= SIZE; length <<= 1 )
	{
		const double angle = -2.0 * pi / length;
		const double wr = std::cos( angle ), wi = std::sin( angle );
		for( int start = 0; start < SIZE; start += length )
		{
			double cr = 1.0, ci = 0.0;
			for( int k = 0; k < length / 2; ++k )
			{
				const int a = start + k, b = a + length / 2;
				const float tr = (float)( re[ b ] * cr - im[ b ] * ci );
				const float ti = (float)( re[ b ] * ci + im[ b ] * cr );
				re[ b ] = re[ a ] - tr;
				im[ b ] = im[ a ] - ti;
				re[ a ] += tr;
				im[ a ] += ti;
				const double next = cr * wr - ci * wi;
				ci = cr * wi + ci * wr;
				cr = next;
			}
		}
	}

	// Scaled so a full-scale sine reads 1.0 (the Hann window halves the amplitude).
	magnitudes.resize( SIZE / 2 );
	const float scale = 4.0f / SIZE;
	for( int i = 0; i < SIZE / 2; ++i )
		magnitudes[ i ] = std::sqrt( re[ i ] * re[ i ] + im[ i ] * im[ i ] ) * scale;
}

}//End namespace audiolink
