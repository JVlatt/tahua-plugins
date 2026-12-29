#include "Recording.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>

namespace audiolink
{
static FILE* OpenFile( const std::string& path, bool write )
{
#ifdef _WIN32
	return _wfopen( std::filesystem::u8path( path ).c_str(), write ? L"wb" : L"rb" );
#else
	return std::fopen( path.c_str(), write ? "wb" : "rb" );
#endif
}

bool RecordingWriter::Open( const std::string& path, int sampleRate, int binCount )
{
	Close();
	file = OpenFile( path, true );
	if( !file )
		return false;
	bins                  = binCount;
	const uint32_t header[ 2 ] = { (uint32_t)sampleRate, (uint32_t)binCount };
	std::fwrite( "TAF1", 1, 4, file );
	std::fwrite( header, sizeof( header ), 1, file );
	return true;
}

void RecordingWriter::Write( double time, const std::vector< float >& spectrumDb )
{
	if( !file || (int)spectrumDb.size() != bins )
		return;
	buffer.resize( bins );
	for( int i = 0; i < bins; ++i )
		buffer[ i ] = (int16_t)std::clamp( std::lround( spectrumDb[ i ] * 100.0f ), -32768L, 32767L );
	std::fwrite( &time, sizeof( time ), 1, file );
	std::fwrite( buffer.data(), sizeof( int16_t ), bins, file );
}

void RecordingWriter::Close()
{
	if( file )
		std::fclose( file );
	file = nullptr;
}

RecordingReader::~RecordingReader()
{
	if( file )
		std::fclose( file );
}

bool RecordingReader::Open( const std::string& path )
{
	file = OpenFile( path, false );
	if( !file )
		return false;
	char magic[ 4 ];
	uint32_t header[ 2 ];
	if( std::fread( magic, 1, 4, file ) != 4 || std::memcmp( magic, "TAF1", 4 ) != 0 ||
	    std::fread( header, sizeof( header ), 1, file ) != 1 )
		return false;
	sampleRate = (int)header[ 0 ];
	bins       = (int)header[ 1 ];
	return bins > 0;
}

bool RecordingReader::Next( double& time, std::vector< float >& magnitudes )
{
	buffer.resize( bins );
	if( !file || std::fread( &time, sizeof( time ), 1, file ) != 1 ||
	    std::fread( buffer.data(), sizeof( int16_t ), bins, file ) != (size_t)bins )
		return false;
	magnitudes.resize( bins );
	for( int i = 0; i < bins; ++i )
		magnitudes[ i ] = std::pow( 10.0f, buffer[ i ] / 100.0f / 20.0f );
	return true;
}

static void PutU32( unsigned char* p, uint32_t v )
{
	for( int i = 0; i < 4; ++i )
		p[ i ] = (unsigned char)( v >> ( 8 * i ) );
}

static void WavHeader( unsigned char* h, int sampleRate, uint32_t frames )
{
	std::memcpy( h, "RIFF", 4 );
	PutU32( h + 4, 36 + frames * 2 );
	std::memcpy( h + 8, "WAVEfmt ", 8 );
	PutU32( h + 16, 16 );
	h[ 20 ] = 1, h[ 21 ] = 0;// PCM
	h[ 22 ] = 1, h[ 23 ] = 0;// mono
	PutU32( h + 24, (uint32_t)sampleRate );
	PutU32( h + 28, (uint32_t)sampleRate * 2 );
	h[ 32 ] = 2, h[ 33 ] = 0; // block align
	h[ 34 ] = 16, h[ 35 ] = 0;// bits
	std::memcpy( h + 36, "data", 4 );
	PutU32( h + 40, frames * 2 );
}

bool WavWriter::Open( const std::string& path, int sampleRate )
{
	Close();
	file = OpenFile( path, true );
	if( !file )
		return false;
	frames = 0;
	unsigned char header[ 44 ];
	WavHeader( header, sampleRate, 0 );
	std::fwrite( header, 1, 44, file );
	return true;
}

void WavWriter::Write( const std::vector< float >& samples )
{
	if( !file )
		return;
	buffer.resize( samples.size() );
	for( size_t i = 0; i < samples.size(); ++i )
		buffer[ i ] = (int16_t)std::clamp( std::lround( samples[ i ] * 32767.0f ), -32768L, 32767L );
	std::fwrite( buffer.data(), 2, buffer.size(), file );
	frames += (uint32_t)buffer.size();
}

void WavWriter::Close()
{
	if( !file )
		return;
	// Sizes are only known at the end: patch them into the header.
	unsigned char size[ 4 ];
	PutU32( size, 36 + frames * 2 );
	std::fseek( file, 4, SEEK_SET );
	std::fwrite( size, 1, 4, file );
	PutU32( size, frames * 2 );
	std::fseek( file, 40, SEEK_SET );
	std::fwrite( size, 1, 4, file );
	std::fclose( file );
	file = nullptr;
}

bool ReadWav( const std::string& path, std::vector< float >& mono, int& sampleRate )
{
	FILE* f = OpenFile( path, false );
	if( !f )
		return false;
	std::vector< unsigned char > data;
	unsigned char chunk[ 4096 ];
	size_t n;
	while( ( n = std::fread( chunk, 1, sizeof( chunk ), f ) ) > 0 )
		data.insert( data.end(), chunk, chunk + n );
	std::fclose( f );
	auto u16 = [ & ]( size_t at ) { return (uint32_t)data[ at ] | ( (uint32_t)data[ at + 1 ] << 8 ); };
	auto u32 = [ & ]( size_t at ) { return u16( at ) | ( u16( at + 2 ) << 16 ); };
	if( data.size() < 12 || std::memcmp( data.data(), "RIFF", 4 ) != 0 || std::memcmp( data.data() + 8, "WAVE", 4 ) != 0 )
		return false;
	int format = 0, channels = 0, bits = 0;
	for( size_t at = 12; at + 8 <= data.size(); )
	{
		const uint32_t size = u32( at + 4 );
		if( std::memcmp( data.data() + at, "fmt ", 4 ) == 0 )
		{
			format     = (int)u16( at + 8 );
			channels   = (int)u16( at + 10 );
			sampleRate = (int)u32( at + 12 );
			bits       = (int)u16( at + 22 );
			if( format == 0xFFFE )// extensible: the real format is in the sub-format GUID
				format = (int)u16( at + 32 );
		}
		else if( std::memcmp( data.data() + at, "data", 4 ) == 0 && channels > 0 )
		{
			const size_t bytes = std::min< size_t >( size, data.size() - at - 8 );
			const int width    = bits / 8;
			const size_t count = bytes / ( width * channels );
			mono.assign( count, 0.0f );
			const unsigned char* p = data.data() + at + 8;
			for( size_t i = 0; i < count; ++i )
			{
				float sum = 0.0f;
				for( int c = 0; c < channels; ++c, p += width )
				{
					if( format == 3 && bits == 32 )
					{
						float v;
						std::memcpy( &v, p, 4 );
						sum += v;
					}
					else if( bits == 16 )
						sum += (int16_t)( p[ 0 ] | ( p[ 1 ] << 8 ) ) / 32768.0f;
					else if( bits == 24 )
						sum += ( (int32_t)( ( p[ 0 ] << 8 ) | ( p[ 1 ] << 16 ) | ( p[ 2 ] << 24 ) ) >> 8 ) / 8388608.0f;
				}
				mono[ i ] = sum / channels;
			}
			return true;
		}
		at += 8 + size + ( size & 1 );
	}
	return false;
}

}//End namespace audiolink
