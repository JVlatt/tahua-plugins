#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

// .taf file: the FFT frames Resolume sent to the plugin, to replay them offline.
// Header: "TAF1", uint32 sample rate, uint32 bin count.
// Frame:  float64 time in seconds, then one int16 per bin = dB * 100.
namespace audiolink
{
class RecordingWriter
{
public:
	~RecordingWriter() { Close(); }
	bool Open( const std::string& path, int sampleRate, int bins );
	void Write( double time, const std::vector< float >& spectrumDb );
	void Close();
	bool IsOpen() const { return file != nullptr; }

private:
	FILE* file = nullptr;
	int bins   = 0;
	std::vector< int16_t > buffer;
};

class RecordingReader
{
public:
	~RecordingReader();
	bool Open( const std::string& path );
	// Fills `magnitudes` (linear, as Resolume sends them). False at the end of the file.
	bool Next( double& time, std::vector< float >& magnitudes );

	int sampleRate = 0;
	int bins       = 0;

private:
	FILE* file = nullptr;
	std::vector< int16_t > buffer;
};

// Mono 16-bit WAV: the sound itself, recorded next to the .taf, to test the kick detector
// offline (AudioLinkReplay file.wav).
class WavWriter
{
public:
	~WavWriter() { Close(); }
	bool Open( const std::string& path, int sampleRate );
	void Write( const std::vector< float >& samples );
	void Close();
	bool IsOpen() const { return file != nullptr; }

private:
	FILE* file      = nullptr;
	uint32_t frames = 0;
	std::vector< int16_t > buffer;
};

// Reads 16-bit or 32-bit float WAV files, mixed down to mono.
bool ReadWav( const std::string& path, std::vector< float >& mono, int& sampleRate );

}//End namespace audiolink
