#pragma once
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "Engine.h"

namespace audiolink
{
constexpr int REPLAY_SPECTRUM_BINS = 160;// log-spaced, 20 Hz - 20 kHz

// State of the analysis at one spectrum of a recording.
struct ReplayPoint
{
	double time;
	float bpm, confidence;
	bool locked, hasTempo;
	double beatPosition;
	int8_t scene;
	double sceneStart;
	float bandDb[ BAND_COUNT ], bandNorm[ BAND_COUNT ];
	float outputs[ MAX_PLOTTED_OUTPUTS ];
	float kickForce;
	bool kickMuffled;
	uint8_t spectrum[ REPLAY_SPECTRUM_BINS ];// (dB + 140) * 1.8
};

// A recording (.wav: the sound, or .taf: spectra) analysed once, in the background, with
// the editor's current settings; then played and navigated freely: every moment is kept.
class ReplaySession
{
public:
	~ReplaySession();

	// Recordings of Documents/Tahua/AudioLink/recordings, newest first; a .wav hides the .taf
	// recorded with it.
	static std::vector< std::string > ListRecordings();

	void Load( const std::string& path, const Config& config );
	bool Busy() const { return busy; }
	float Progress() const { return progress; }
	bool Ready() const;
	std::string Error() const;
	std::string Path() const;
	bool HasSound() const;// the recording has its sound (WAV): it can be heard while playing
	double Duration() const;

	void Play();
	void Pause();
	bool Playing() const { return playing; }
	void Seek( double seconds );
	void SetSpeed( float speed );
	float Speed() const { return speed; }
	double Position();// seconds from the start; moves while playing

	// What the editor shows at `seconds`: the live snapshot `base` (settings, macros...) with
	// the analysis replaced by the recording's.
	Snapshot At( double seconds, const Snapshot& base ) const;
	// Every analysed moment, for the overview of the whole recording.
	const std::vector< HistoryFrame >& Overview() const { return overview; }

private:
	void Analyse( std::string path, Config config );
	void StopSound();
	void StartSound();

	std::thread worker;
	std::atomic< bool > busy{ false };
	std::atomic< bool > cancel{ false };
	std::atomic< float > progress{ 0.0f };
	mutable std::mutex mutex;// guards what the worker fills
	bool ready = false;
	std::string error, path;

	std::vector< ReplayPoint > points;
	std::vector< Marker > markers;
	std::vector< HistoryFrame > overview;
	std::vector< float > spectrumHz;
	std::vector< int16_t > sound;// mono, when the recording is a WAV
	int soundRate = 0;

	bool playing      = false;
	float speed       = 1.0f;
	double playFrom   = 0.0;// position when play started
	double playClock  = 0.0;// Now() when play started
	double pausedAt   = 0.0;
	std::vector< unsigned char > soundBuffer;// what the sound card is playing (WAV in memory)
};

}//End namespace audiolink
