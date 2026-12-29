#include "KickDetector.h"
#include <algorithm>
#include <cmath>

namespace audiolink
{
static constexpr float FAST_ATTACK   = 0.0005f;// seconds
static constexpr float FAST_RELEASE  = 0.020f;
static constexpr float SLOW_ATTACK   = 0.060f;
static constexpr float SLOW_RELEASE  = 0.200f;
static constexpr float GATE          = 1e-3f;  // -60 dB full scale
static constexpr float REFRACTORY    = 0.060f; // seconds between two attacks
static constexpr float MEASURE       = 0.020f; // seconds over which the peaks are measured

float KickDetector::Biquad::Run( float x )
{
	const float y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
	x2            = x1;
	x1            = x;
	y2            = y1;
	y1            = y;
	return y;
}

float KickDetector::Envelope::Run( float x, float attack, float release )
{
	value += ( x - value ) * ( x > value ? attack : release );
	return value;
}

enum class Shape
{
	LowPass,
	HighPass,
	BandPass
};

// RBJ audio-EQ-cookbook biquads.
static void Design( float* c, Shape shape, double hz, double q, int rate )
{
	const double pi = 3.14159265358979323846;
	const double w  = 2.0 * pi * hz / rate;
	const double cw = std::cos( w ), alpha = std::sin( w ) / ( 2.0 * q );
	double b0, b1, b2;
	switch( shape )
	{
	case Shape::LowPass: b0 = ( 1 - cw ) / 2, b1 = 1 - cw, b2 = ( 1 - cw ) / 2; break;
	case Shape::HighPass: b0 = ( 1 + cw ) / 2, b1 = -( 1 + cw ), b2 = ( 1 + cw ) / 2; break;
	default: b0 = alpha, b1 = 0.0, b2 = -alpha; break;
	}
	const double a0 = 1 + alpha;
	c[ 0 ]          = (float)( b0 / a0 );
	c[ 1 ]          = (float)( b1 / a0 );
	c[ 2 ]          = (float)( b2 / a0 );
	c[ 3 ]          = (float)( -2 * cw / a0 );
	c[ 4 ]          = (float)( ( 1 - alpha ) / a0 );
}

void KickDetector::Setup( int sampleRate )
{
	rate = sampleRate;
	auto set = [ & ]( Biquad& f, Shape shape, double hz, double q ) {
		float c[ 5 ];
		Design( c, shape, hz, q, sampleRate );
		f = Biquad();
		f.b0 = c[ 0 ], f.b1 = c[ 1 ], f.b2 = c[ 2 ], f.a1 = c[ 3 ], f.a2 = c[ 4 ];
	};
	set( subFilter, Shape::LowPass, 90.0, 0.707 );
	set( punchFilter, Shape::BandPass, 130.0, 0.9 );
	set( clickHigh, Shape::HighPass, 2000.0, 0.707 );
	set( clickLow, Shape::LowPass, 5000.0, 0.707 );
	auto coef = [ & ]( float seconds ) { return 1.0f - std::exp( -1.0f / ( seconds * sampleRate ) ); };
	attackCoef  = coef( FAST_ATTACK );
	releaseCoef = coef( FAST_RELEASE );
	slowAttack  = coef( SLOW_ATTACK );
	slowRelease = coef( SLOW_RELEASE );
}

static float Db( float x )
{
	return 20.0f * std::log10( std::max( x, 1e-7f ) );
}

void KickDetector::Push( const float* samples, int count, double lastTime, int sampleRate, std::vector< KickHit >& out )
{
	if( sampleRate != rate )
		Setup( sampleRate );
	const int refractory = (int)( REFRACTORY * rate );
	for( int i = 0; i < count; ++i )
	{
		const float x     = samples[ i ];
		const float sub   = subFast.Run( std::abs( subFilter.Run( x ) ), attackCoef, releaseCoef );
		const float punch = punchFast.Run( std::abs( punchFilter.Run( x ) ), attackCoef, releaseCoef );
		const float click = clickFast.Run( std::abs( clickLow.Run( clickHigh.Run( x ) ) ), attackCoef, releaseCoef );
		const float low   = sub + punch;
		const float slow  = lowSlow.value;// level before this sample, the reference for the jump
		lowSlow.Run( low, slowAttack, slowRelease );
		++sinceOnset;

		if( measuring >= 0 )
		{
			lowPeak   = std::max( lowPeak, low );
			subPeak   = std::max( subPeak, sub );
			punchPeak = std::max( punchPeak, punch );
			clickPeak = std::max( clickPeak, click );
			if( measuring-- == 0 )
			{
				pending.attack = Db( lowPeak ) - Db( baseline );
				pending.sub    = Db( subPeak );
				pending.punch  = Db( punchPeak );
				pending.click  = Db( clickPeak );
				out.push_back( pending );
				measuring = -1;
			}
		}

		if( low < rearmRatio * slow )
			armed = true;
		else if( armed && measuring < 0 && sinceOnset > refractory && low > GATE && low > onsetRatio * slow )
		{
			armed        = false;
			sinceOnset   = 0;
			measuring    = (int)( MEASURE * rate );
			pending.time = lastTime - (double)( count - 1 - i ) / rate;
			baseline     = slow;
			lowPeak = subPeak = punchPeak = clickPeak = 0.0f;
		}
	}
}

}//End namespace audiolink
