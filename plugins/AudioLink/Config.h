#pragma once
#include <string>
#include <vector>

// Everything the user tunes in the editor. Saved as one XML file per preset slot.
namespace audiolink
{
enum class Source
{
	Energy,
	Kick,
	KickForce,// force of the last kick, 0..1 (its event: each kick)
	Bass,
	Hats,
	Lead,
	Custom,
	Beat,     // predicted beat, fired early by the anticipation
	BeatPhase,// 0..1 ramp over one beat
	BarPhase, // 0..1 ramp over one bar (4 beats)
	Calm,     // 1 while in that tier
	Groove,
	Build,
	Intensity,// the current tier's value (one per tier)
	AllKicks, // every kick hit, rolls included (its event: each hit); value: its force
	Count
};

enum class Mode
{
	Follow,// the output follows the source value
	Pulse, // each event fires a flash that decays over the release time
	Step,  // each event moves one step forward (colours, positions...)
	Count
};

// Intensity tiers of the music, from the calmest. Each output has a value per tier.
enum class Scene
{
	Calm,      // a kick expected but not there with the sound dropping, no kick, a kick without percussion,
	           // a soft kick, or a kick off the beat grid (two tracks mixed)
	Groove,
	Build,     // kick growing stronger towards the drop, or muffled under rising highs
	Count
};
constexpr int SCENE_COUNT = (int)Scene::Count;

struct Band
{
	float lowHz;
	float highHz;
};

struct Output
{
	std::string name    = "Sortie";
	bool enabled        = true;
	std::string address = "/composition/layers/1/video/opacity";
	Source source       = Source::Kick;
	Mode mode           = Mode::Pulse;
	Band custom         = { 100.0f, 400.0f };
	float minValue      = 0.0f;
	float maxValue      = 1.0f;
	float attackMs      = 5.0f;
	float releaseMs     = 250.0f;
	float curve         = 1.0f;// exponent applied to the 0..1 value
	int everyN          = 1;   // Pulse / Step: react to one event out of N
	int steps           = 4;   // Step: number of positions between min and max
	float scene[ SCENE_COUNT ] = { 1.0f, 1.0f, 1.0f };// intensity per scene, 0 = off
};

struct Config
{
	std::string name = "Psytrance";
	std::string host = "127.0.0.1";
	int port         = 7000;

	Band kick   = { 35.0f, 110.0f };
	Band bass   = { 60.0f, 250.0f };
	Band hats   = { 7000.0f, 14000.0f };
	Band lead   = { 500.0f, 3000.0f };
	float gateDb    = -70.0f;// below this level a band is silent
	float dynamicDb = 24.0f; // range mapped to 0..1 under the band's recent peak

	float minBpm         = 125.0f;
	float maxBpm         = 180.0f;
	float anticipationMs = 40.0f;
	float breakdownBeats    = 12.0f;// no kick for this long: breakdown; also how long the forced calm lasts
	float minBreakdownBeats = 16.0f;// a breakdown at least this long ends in a build-up or a drop
	float maxFlashPerSec    = 8.0f; // anti-strobe limit for Pulse outputs

	bool sendTempo            = true;
	std::string tempoAddress  = "/composition/tempocontroller/tempo";
	std::string resyncAddress = "/composition/tempocontroller/resync";
	std::string sceneAddress[ SCENE_COUNT ];// sent with an int 1 when the scene starts

	std::vector< Output > outputs;
};

Config DefaultConfig();
bool LoadConfig( const std::string& path, Config& config );
bool SaveConfig( const std::string& path, const Config& config );

std::string DataDir();// Documents/Tahua/AudioLink, created on demand
std::string PresetPath( int slot );
std::string NewRecordingPath();

const char* SourceName( Source source );
const char* ModeName( Mode mode );
const char* SceneName( Scene scene );
bool IsContinuous( Source source );// false for sources that only make sense as events

}//End namespace audiolink
