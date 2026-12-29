#pragma once
#include <chrono>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <vector>
#include "Analyzer.h"
#include "AudioCapture.h"
#include "Config.h"
#include "Osc.h"
#include "Recording.h"

namespace audiolink
{
constexpr int MAX_PLOTTED_OUTPUTS = 16;
constexpr double HISTORY_SECONDS  = 30.0;

struct HistoryFrame
{
	double time;
	float band[ BAND_COUNT ];
	float output[ MAX_PLOTTED_OUTPUTS ];
	int8_t scene;
};

enum MarkerKind
{
	MARKER_KICK,
	MARKER_HAT,
	MARKER_BAR,
	MARKER_BEAT
};

struct Marker
{
	double time;
	MarkerKind kind;
	float value  = 0.0f; // kicks: force 0..1
	bool muffled = false;// kicks: lost their click
};

// What reaches the plugin: is it rendered, does sound come in?
struct Diagnostics
{
	bool rendered    = false;// Resolume rendered the plugin during the last half second
	int fftBins      = 0;
	float fftMax     = 0.0f;// largest magnitude of the last spectrum (1 = full scale)
	float renderRate = 0.0f;// Process() calls per second
	float audioRate  = 0.0f;// spectra analysed per second
	std::string status;     // audio device in use, or why it does not work
	int sampleRate   = 0;
};

// Copy of everything the editor draws, taken under the engine's lock.
struct Snapshot
{
	double time = 0.0;
	std::vector< float > spectrumDb;
	std::vector< float > spectrumHz;// frequency of each spectrumDb value; empty: bin i is at i * binHz
	float binHz = 0.0f;
	float bandDb[ BAND_COUNT ]   = {};
	float bandNorm[ BAND_COUNT ] = {};
	float bpm        = 0.0f;
	float confidence = 0.0f;
	bool locked      = false;
	bool hasTempo    = false;
	double beatPosition = 0.0;
	Scene scene      = Scene::Calm;
	double sceneStart = 0.0;
	std::vector< HistoryFrame > history;
	std::vector< Marker > markers;
	std::vector< float > outputs;// last value of each output, 0..1 before the min / max mapping
	bool audio       = false;    // sound arrived during the last second
	float kickForce  = 0.0f;     // force of the last kick, 0..1
	bool kickMuffled = false;
	bool recording   = false;
	std::string recordingPath;
	double recordingSeconds = 0.0;
	bool calibrating = false;
	int presetSlot   = 1;
	Macros macros;
	Diagnostics diagnostics;
};

// One per plugin instance. The render thread calls Process(); the editor thread reads
// snapshots and changes the config; both go through the mutex.
class Engine
{
public:
	Engine();

	// Plugin: analyses what the audio device captured since the last call.
	void ProcessCapture( const Macros& macros );
	// Replay tools: analyses the given spectra (consumed), then updates the outputs at `time`.
	void Process( double time, std::vector< SpectrumFrame >& frames, int sampleRate, const Macros& macros );

	static std::vector< AudioDevice > ListDevices();
	AudioDevice GetDevice() const;
	void SetDevice( const AudioDevice& device );// remembered for the next sessions

	void LoadPreset( int slot );
	bool SavePreset();
	int PresetSlot() const;

	Snapshot GetSnapshot() const;
	Diagnostics GetDiagnostics() const;
	Config GetConfig() const;
	void SetConfig( const Config& config );

	void Tap();
	void ForceDrop();
	void ForceBreakdown();
	void Calibrate();
	void SetRecording( bool on );
	void TestOutput( int index );

	void EnableOsc( bool enabled );         // off for the offline replay tool
	const Analyzer& GetAnalyzer() const { return analyzer; }// not locked: replay tool only
	// Not locked either: for the replay analysis, which owns its engine.
	float LastKickForce() const { return lastKickForce; }
	bool LastKickMuffled() const { return lastKickMuffled; }
	std::vector< float > OutputValues() const;// 0..1, before the min / max mapping

private:
	struct OutputState
	{
		float value = 0.0f;// 0..1 before curve / scene / intensity
		float shown = 0.0f;// 0..1 after them
		float sent  = -1.0f;
		int count   = 0;
		int step    = 0;
		double lastPulse = -1e9;
		bool test   = false;
		BandTracker band;// Source::Custom
		bool customOnset = false;
	};
	void UpdateOutputs( double time, float dt );
	void SendOsc( double time );
	Diagnostics DiagnosticsLocked() const;

	mutable std::mutex mutex;
	Config config = DefaultConfig();
	int slot      = 1;
	Analyzer analyzer;
	OscSender osc;
	Macros macros;
	std::vector< OutputState > states = std::vector< OutputState >( config.outputs.size() );
	std::deque< HistoryFrame > history;
	std::deque< Marker > markers;
	AudioCapture capture;
	AudioDevice device;
	bool captureStarted = false;
	std::vector< std::string > releaseNextFrame;// trigger addresses that get a 0 after their 1
	double lastTime  = -1.0;
	double lastAudio = -1e9;
	float sentBpm    = 0.0f;
	float lastKickForce   = 0.0f;
	float lastAnyKickForce = 0.0f;// force of the last kick hit, rolls included
	bool lastKickMuffled  = false;
	double lastTempoSend = -1e9;
	bool oscEnabled  = true;

	Diagnostics diagnostics;// all fields but `rendered`, updated by Process()
	std::chrono::steady_clock::time_point lastProcessWall;
	double rateStart  = 0.0;
	int framesCounted = 0;
	int audioCounted  = 0;

	RecordingWriter recorder;
	WavWriter wav;
	bool wantRecording = false;
	std::string recordingPath;
	double recordingStart = 0.0;
};

}//End namespace audiolink
