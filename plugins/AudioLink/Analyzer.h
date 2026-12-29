#pragma once
#include <deque>
#include <vector>
#include "Config.h"
#include "KickDetector.h"

namespace audiolink
{
// Level and onsets of one frequency band of the spectrum.
class BandTracker
{
public:
	// db: per-bin spectrum in dB. refractory: minimum seconds between two onsets.
	void Process( const std::vector< float >& db, float binHz, const Band& band, const Config& config,
	              float sensitivity, double time, float dt, float refractory, bool calibrating );
	void Reset();

	float db        = -140.0f;// band level
	float norm      = 0.0f;   // level after auto-gain, 0..1
	float flux      = 0.0f;   // onset strength: mean dB rise of the band's bins
	float threshold = 0.0f;   // adaptive onset threshold
	bool onset      = false;  // an onset started this frame
	double lastOnset = -1e9;

private:
	std::vector< float > previous;
	float peakDb  = -140.0f;
	float fluxAvg = 0.0f;
	float fluxDev = 0.0f;
	bool armed    = true;
	int firstBin  = -1;
	int lastBin   = -1;
};

enum BandId
{
	BAND_ENERGY,
	BAND_KICK,
	BAND_BASS,
	BAND_HATS,
	BAND_LEAD,
	BAND_COUNT
};

struct Macros
{
	float sensitivity = 0.5f;
	float intensity   = 1.0f;
	bool autoScenes   = true;
	bool freeze       = false;
	bool bypass       = false;
};

// Detection thresholds. The defaults are the plugin's; the calibration bench varies them.
struct Tuning
{
	float minGridShare        = 0.1f; // onset share on the beat needed to trust the grid
	float kickStrengthShare   = 0.3f; // onset strength, vs the recent kicks, to count as a kick
	float returnStrengthShare = 0.8f; // ... to end a break: the kick is back (bass notes must not)
	// Intensity tiers (kick force 0..1; highs: dB change of the hats band per frame; dB against
	// the usual groove; beats).
	float calmForce           = 0.75f;// calm: a kick softer than this
	float percsSpread         = 1.5f; // percussion: the highs' movement varies this much (attacks)...
	float highsMove           = 1.2f; // ... highs: they move this much on average (under it: no highs)
	float densePercs          = 2.0f; // calm: quiet highs with fewer percussion attacks than this per beat
	float lateBeats           = 1.5f; // calm at once: no kick for this many beats (one expected did not come)...
	float quietDb             = 6.0f; // ... and the rest of the sound (mids, highs) this far under its level with the kick
	float shiftedForce        = 0.6f; // calm: hits at least this strong, one beat apart...
	float shiftedPhase        = 0.15f;// ... this far off the beat (share of a beat), for half of them
	float holdDownBeats       = 4.0f; // a calmer tier shows once wanted this long
	float holdUpBeats         = 4.0f; // a more intense one
	float dropGapBeats        = 16.0f;// drop: full kick back after this many beats without kick (or after a build-up's cut)
	float anyKickForce        = 0.85f;// "all kicks" source: hits at least this strong (rolls included)
	float minKickForce        = 0.2f; // hits weaker than this kick force (0..1, vs the strongest kicks) are no kicks; 0 = off
	float tempoChangeShare    = 0.35f;// a new tempo needs this share of the onsets on its beats
	double tempoChangeTime    = 4.0;  // ... for this many seconds
	float breakBeats          = 3.0f; // break: no kick for this many beats...
	float breakKickDb         = 8.0f; // ... and the kick level this far under the groove
	float breakKickDbBuild    = 20.0f;// ... (in a build-up, where the kick is muffled)
	float goneKickDb          = 20.0f;// the break shows at once when the kick level fell this far under its peak
};

// What happened during the last Process() call.
struct FrameEvents
{
	bool band[ BAND_COUNT ] = {};// onsets; for the kick: kicks accepted by the tempo tracker
	bool beat       = false;     // predicted beat, fired `anticipation` early
	bool bar        = false;     // predicted beat that starts a bar
	int sceneEntered = -1;       // Scene that started this frame, or -1
	bool resync     = false;     // the bar start was just set (drop, tap)
	float kickForce = 0.0f;      // force of the last kick accepted this frame (0 = none), 0..1
	bool kickMuffled = false;    // ... which lost its click
	bool anyKick    = false;     // a kick hit, on the beat grid or not (rolls): force at least Tuning::anyKickForce
	float hitForce  = -1.0f;     // force of the last low-end hit this frame, before any test (-1 = none)
};

// Spectrum -> bands, kick detection, tempo and phase tracking, breakdown / build-up / drop scenes.
class Analyzer
{
public:
	// magnitudes: Resolume's FFT buffer, or nullptr when no new audio arrived since the last call
	// (the clock and the scenes still advance).
	// hits: kick attacks measured on the sound, or nullptr to read them from the spectrum.
	void Process( double time, const float* magnitudes, int count, float sampleRate, const Config& config, const Macros& macros,
	              const std::vector< KickHit >* hits = nullptr );

	// Applied at the start of the next Process() call.
	struct Requests
	{
		bool tap       = false;// this beat is beat 1; two taps or more also set the tempo
		bool drop      = false;
		bool breakdown = false;
	} requests;
	void Calibrate( double time );

	// Beats elapsed since the last bar start (fractional part = position inside the beat).
	double BeatPosition( double time ) const;
	bool HasTempo() const { return hasBeat; }
	// Smoothed force of the last few kicks (1 until kicks are measured on the sound).
	float KickForceAverage() const { return haveForce ? forceAvg : 1.0f; }
	bool Calibrating( double time ) const { return time < calibrateUntil; }

	std::vector< float > spectrumDb;
	float binHz = 0.0f;
	BandTracker bands[ BAND_COUNT ];
	FrameEvents events;
	Tuning tuning;

	float bpm        = 140.0f;
	float confidence = 0.0f;// share of the recent kick-band onsets that fall on the beat grid
	float lockScore  = 0.0f;
	bool locked      = false;
	double period    = 60.0 / 140.0;
	double nextBeat  = 0.0;
	long long beatIndex = 0;// index of the beat at nextBeat - period
	Scene scene      = Scene::Calm;
	double sceneStart = 0.0;
	double lastKick  = -1e9;
	bool kickMissing        = false;// no strong kick for Tuning::breakBeats and its level fell
	double kickMissingSince = -1e9; // last strong kick before it went missing

private:
	void Tap( double time );
	void ForceDrop( double time );
	void ForceBreakdown( double time, const Config& config );
	void EstimateTempo( double time, const Config& config );
	void OnKickOnset( double time, float strength );
	void MeasureForce( const KickHit* hit );
	float Fold( double time, double foldPeriod, std::vector< float >& bins ) const;
	float Share( double time, double foldPeriod, double* offset ) const;
	void AdvanceClock( double time, const Config& config );
	void UpdateScene( double time, const Macros& macros, bool kickBackNow );
	void EnterScene( Scene next, double time );
	void SetDownbeat( double beatTime );

	bool started          = false;
	double lastTime       = -1.0;
	double lastEstimate   = -1e9;
	double calibrateUntil = -1.0;
	bool hasBeat          = false;
	long long downbeatIndex = 0;   // beat index that starts a bar
	long long emittedBeat   = -1;  // last beat index fired through events.beat
	struct Onset
	{
		double time;
		float strength;
	};
	std::deque< Onset > onsets;// raw kick-band onsets, for the tempo and the beat grid
	std::deque< double > kicks;// kicks accepted on the grid, to refine the tempo
	std::deque< double > taps;
	float pendingBpm      = 0.0f;  // candidate new tempo
	double pendingSince   = 0.0;   // when it was first seen
	double forcedUntil    = -1.0;  // a forced calm holds until then
	Scene pendingScene       = Scene::Calm;// tier wanted, waiting to hold long enough
	double pendingSceneSince = 0.0;
	double lastStrongKick    = -1e9;// last kick strong enough to say the kick is there
	double lastStrongOnset   = -1e9;// last kick-band onset as strong as the recent kicks, on the grid or not
	struct StrongHit
	{
		double time;
		bool shifted;// one beat after the previous strong hit, but off the beat grid
	};
	std::deque< StrongHit > strongHits;// strong low-end hits of the last 2 bars
	double lastStrongHit = -1e9;
	bool buildBeforeGap  = false;// the kick went missing during a build-up (its cut, before the drop)
	bool dropChance        = false;// the kick just came back where a drop may be (after a build-up's cut, a long gap)
	double dropChanceUntil = -1e9;
	Scene sceneBeforeGap   = Scene::Calm;// tier when the kick went missing, back when it returns
	float kickStrength       = 0.0f;// typical onset strength of the recent kicks on the grid

	// Energy, hats and kick levels (dB) of the groove (kick on), the reference of the tiers.
	float grooveKick   = 0.0f;
	float grooveTime   = 0.0f; // seconds of full groove heard so far
	bool grooveKnown   = false;
	float kickShort    = -140.0f;// kick and hats levels over about the last beat
	float highsMean    = 0.0f;   // movement of the highs over the last 2 s or so, and its square
	float highsSquare  = 0.0f;
	float percsRate    = 0.0f;   // percussion attacks per second, over the last 2 s or so
	float kickPeak     = -140.0f;// recent peak of the kick level (dB), falling slowly
	float restFast     = -140.0f;// level of the mids and highs over the last 0.2 s or so
	float restKick     = -140.0f;// ... and over the last seconds with the kick on
	bool kickCutHeld   = false;  // the kick was cut with the sound: missing until a strong kick comes back
	float forceRef          = 0.0f;// body level (dB) of the strongest recent kicks
	float clickRef          = 0.0f;// click minus body (dB) of the full kicks
	bool forceKnown         = false;
	bool haveForce          = false;// kick forces come from the sound (not a spectrum replay)
	float forceAvg          = 0.0f; // smoothed force of the last few kicks
};

}//End namespace audiolink
