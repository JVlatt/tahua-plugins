#pragma once
// Spectrogram picture of a stretch of a replay, with what the analyser detected on top:
//   - log frequency 20 Hz (bottom) to 16 kHz (top), colour = level;
//   - a white tick every second, a taller one every 10 s (time axis along the top);
//   - red dots under the ticks: kicks accepted by the tempo tracker;
//   - bottom strip: scene (grey normal, cyan break, blue breakdown, orange build-up, pink drop).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

class Spectrogram
{
public:
	Spectrogram( double from, double to, std::string path ) :
		from( from ), to( to ), path( std::move( path ) ), columns( WIDTH )
	{
	}

	bool Covers( double time ) const { return time >= from && time < to; }

	void Add( double time, const std::vector< float >& db, float binHz, bool kick, int scene )
	{
		Column& c = columns[ std::clamp( (int)( ( time - from ) / ( to - from ) * WIDTH ), 0, WIDTH - 1 ) ];
		if( c.db.empty() )
			c.db.assign( HEIGHT, -200.0f );
		for( int y = 0; y < HEIGHT; ++y )// max over the frames that land in this column
		{
			const double hz = 20.0 * std::pow( 16000.0 / 20.0, (double)y / ( HEIGHT - 1 ) );
			const int bin   = std::clamp( (int)std::lround( hz / binHz ), 1, (int)db.size() - 1 );
			c.db[ y ]       = std::max( c.db[ y ], db[ bin ] );
		}
		c.kick  = c.kick || kick;
		c.scene = scene;
	}

	bool Write() const
	{
		const int total  = HEIGHT + STRIP + RULER;
		const int stride = WIDTH * 3;// multiple of 4 as WIDTH is
		std::vector< unsigned char > pixels( (size_t)stride * total, 0 );
		auto put = [ & ]( int x, int yFromTop, unsigned char r, unsigned char g, unsigned char b ) {
			unsigned char* p = &pixels[ (size_t)( total - 1 - yFromTop ) * stride + x * 3 ];// BMP rows go bottom-up
			p[ 0 ] = b;
			p[ 1 ] = g;
			p[ 2 ] = r;
		};
		for( int x = 0; x < WIDTH; ++x )
		{
			const Column& c = columns[ x ];
			const double t  = from + ( to - from ) * x / WIDTH;
			const double t1 = from + ( to - from ) * ( x + 1 ) / WIDTH;
			if( std::floor( t1 ) > std::floor( t ) )// tick at each whole second
			{
				const int length = (long long)std::floor( t1 ) % 10 == 0 ? RULER : RULER / 3;
				for( int y = 0; y < length; ++y )
					put( x, y, 255, 255, 255 );
			}
			if( c.kick )
				for( int y = RULER - 6; y < RULER; ++y )
					put( x, y, 255, 40, 40 );
			for( int y = 0; y < HEIGHT && !c.db.empty(); ++y )
			{
				const float v = std::clamp( ( c.db[ y ] + 90.0f ) / 70.0f, 0.0f, 1.0f );// -90..-20 dB
				put( x, RULER + HEIGHT - 1 - y, (unsigned char)( 255 * std::min( 1.0f, v * 1.6f ) ),
				     (unsigned char)( 255 * std::clamp( v * 1.6f - 0.6f, 0.0f, 1.0f ) ), (unsigned char)( 255 * v * 0.35f ) );
			}
			static const unsigned char sceneColor[ 5 ][ 3 ] = { { 90, 90, 100 }, { 80, 205, 215 }, { 60, 110, 240 }, { 240, 165, 40 }, { 240, 60, 160 } };
			const unsigned char* s = sceneColor[ std::clamp( c.scene, 0, 4 ) ];
			for( int y = 0; y < STRIP; ++y )
				put( x, RULER + HEIGHT + y, s[ 0 ], s[ 1 ], s[ 2 ] );
		}

		FILE* f = std::fopen( path.c_str(), "wb" );
		if( !f )
			return false;
		const unsigned int dataSize = (unsigned int)pixels.size();
		const unsigned int fileSize = 54 + dataSize;
		unsigned char header[ 54 ] = { 'B', 'M' };
		auto u32 = [ & ]( int at, unsigned int v ) {
			for( int i = 0; i < 4; ++i )
				header[ at + i ] = (unsigned char)( v >> ( 8 * i ) );
		};
		u32( 2, fileSize );
		u32( 10, 54 );
		u32( 14, 40 );
		u32( 18, WIDTH );
		u32( 22, total );
		header[ 26 ] = 1; // planes
		header[ 28 ] = 24;// bits per pixel
		u32( 34, dataSize );
		std::fwrite( header, 1, 54, f );
		std::fwrite( pixels.data(), 1, pixels.size(), f );
		std::fclose( f );
		return true;
	}

private:
	static constexpr int WIDTH  = 1600;
	static constexpr int HEIGHT = 360;
	static constexpr int STRIP  = 14;
	static constexpr int RULER  = 24;
	struct Column
	{
		std::vector< float > db;
		bool kick = false;
		int scene = 0;
	};
	double from, to;
	std::string path;
	std::vector< Column > columns;
};
