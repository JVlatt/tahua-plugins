#include "Config.h"
#include <ctime>
#include <filesystem>
#include <pugixml.hpp>
#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#endif

namespace fs = std::filesystem;

namespace audiolink
{
static const char* const SOURCE_NAMES[] = { "Énergie", "Kick", "Force du kick", "Basse", "Hats", "Lead", "Bande perso",
	                                        "Temps", "Phase temps", "Phase mesure", "Calme", "Groove", "Montée",
	                                        "Intensité", "Tous les kicks" };
static const char* const MODE_NAMES[]   = { "Suivre", "Impulsion", "Pas à pas" };
static const char* const SCENE_NAMES[]  = { "Calme", "Groove", "Montée" };
// Stable identifiers written to the XML: display names may change, files must keep loading.
static const char* const SOURCE_KEYS[] = { "energy", "kick", "kickforce", "bass", "hats", "lead", "custom",
	                                       "beat", "beatphase", "barphase", "calm", "groove", "build",
	                                       "intensity", "allkicks" };
static const char* const MODE_KEYS[]   = { "follow", "pulse", "step" };
static const char* const SCENE_KEYS[]  = { "calm", "groove", "build" };

const char* SourceName( Source source )
{
	return SOURCE_NAMES[ (int)source ];
}
const char* ModeName( Mode mode )
{
	return MODE_NAMES[ (int)mode ];
}
const char* SceneName( Scene scene )
{
	return SCENE_NAMES[ (int)scene ];
}
bool IsContinuous( Source source )
{
	return source != Source::Beat;
}

Config DefaultConfig()
{
	Config c;
	Output flash;
	flash.name    = "Flash kick";
	flash.address = "/composition/layers/1/video/opacity";
	flash.source  = Source::Beat;
	flash.mode    = Mode::Pulse;
	flash.minValue  = 0.3f;
	flash.releaseMs = 180.0f;
	flash.scene[ (int)Scene::Calm ]       = 0.0f;
	c.outputs.push_back( flash );

	Output colour;
	colour.name    = "Couleur / 4 temps";
	colour.address = "/composition/layers/1/video/effects/hueshift/effect/hue";
	colour.source  = Source::Beat;
	colour.mode    = Mode::Step;
	colour.everyN  = 4;
	colour.steps   = 4;
	colour.maxValue = 0.75f;
	c.outputs.push_back( colour );

	Output bass;
	bass.name     = "Basse";
	bass.address  = "/composition/layers/2/video/opacity";
	bass.source   = Source::Bass;
	bass.mode     = Mode::Follow;
	bass.attackMs = 10.0f;
	bass.releaseMs = 120.0f;
	c.outputs.push_back( bass );
	return c;
}

static void WriteBand( pugi::xml_node node, const char* name, const Band& band )
{
	pugi::xml_node b = node.append_child( name );
	b.append_attribute( "low" ).set_value( band.lowHz );
	b.append_attribute( "high" ).set_value( band.highHz );
}

static void ReadBand( pugi::xml_node node, const char* name, Band& band )
{
	pugi::xml_node b = node.child( name );
	if( !b )
		return;
	band.lowHz  = b.attribute( "low" ).as_float( band.lowHz );
	band.highHz = b.attribute( "high" ).as_float( band.highHz );
}

template< typename E, size_t N >
static E ReadEnum( pugi::xml_attribute attribute, const char* const ( &keys )[ N ], E fallback )
{
	for( size_t i = 0; i < N; ++i )
		if( std::string( attribute.as_string() ) == keys[ i ] )
			return (E)i;
	return fallback;
}

bool SaveConfig( const std::string& path, const Config& c )
{
	pugi::xml_document doc;
	pugi::xml_node root = doc.append_child( "AudioLink" );
	root.append_attribute( "version" ).set_value( 1 );
	root.append_attribute( "name" ).set_value( c.name.c_str() );

	pugi::xml_node osc = root.append_child( "Osc" );
	osc.append_attribute( "host" ).set_value( c.host.c_str() );
	osc.append_attribute( "port" ).set_value( c.port );

	pugi::xml_node bands = root.append_child( "Bands" );
	WriteBand( bands, "Kick", c.kick );
	WriteBand( bands, "Bass", c.bass );
	WriteBand( bands, "Hats", c.hats );
	WriteBand( bands, "Lead", c.lead );
	bands.append_attribute( "gateDb" ).set_value( c.gateDb );
	bands.append_attribute( "dynamicDb" ).set_value( c.dynamicDb );

	pugi::xml_node tempo = root.append_child( "Tempo" );
	tempo.append_attribute( "minBpm" ).set_value( c.minBpm );
	tempo.append_attribute( "maxBpm" ).set_value( c.maxBpm );
	tempo.append_attribute( "anticipationMs" ).set_value( c.anticipationMs );
	tempo.append_attribute( "send" ).set_value( c.sendTempo );
	tempo.append_attribute( "address" ).set_value( c.tempoAddress.c_str() );
	tempo.append_attribute( "resyncAddress" ).set_value( c.resyncAddress.c_str() );

	pugi::xml_node scenes = root.append_child( "Scenes" );
	scenes.append_attribute( "breakdownBeats" ).set_value( c.breakdownBeats );
	scenes.append_attribute( "minBreakdownBeats" ).set_value( c.minBreakdownBeats );
	scenes.append_attribute( "maxFlashPerSec" ).set_value( c.maxFlashPerSec );
	for( int s = 0; s < SCENE_COUNT; ++s )
		scenes.append_attribute( ( std::string( SCENE_KEYS[ s ] ) + "Address" ).c_str() ).set_value( c.sceneAddress[ s ].c_str() );

	pugi::xml_node outputs = root.append_child( "Outputs" );
	for( const Output& o : c.outputs )
	{
		pugi::xml_node n = outputs.append_child( "Output" );
		n.append_attribute( "name" ).set_value( o.name.c_str() );
		n.append_attribute( "enabled" ).set_value( o.enabled );
		n.append_attribute( "address" ).set_value( o.address.c_str() );
		n.append_attribute( "source" ).set_value( SOURCE_KEYS[ (int)o.source ] );
		n.append_attribute( "mode" ).set_value( MODE_KEYS[ (int)o.mode ] );
		n.append_attribute( "customLow" ).set_value( o.custom.lowHz );
		n.append_attribute( "customHigh" ).set_value( o.custom.highHz );
		n.append_attribute( "min" ).set_value( o.minValue );
		n.append_attribute( "max" ).set_value( o.maxValue );
		n.append_attribute( "attackMs" ).set_value( o.attackMs );
		n.append_attribute( "releaseMs" ).set_value( o.releaseMs );
		n.append_attribute( "curve" ).set_value( o.curve );
		n.append_attribute( "everyN" ).set_value( o.everyN );
		n.append_attribute( "steps" ).set_value( o.steps );
		for( int s = 0; s < SCENE_COUNT; ++s )
			n.append_attribute( SCENE_KEYS[ s ] ).set_value( o.scene[ s ] );
	}

	std::error_code ec;
	fs::create_directories( fs::u8path( path ).parent_path(), ec );
	return doc.save_file( fs::u8path( path ).c_str(), "  " );
}

bool LoadConfig( const std::string& path, Config& c )
{
	pugi::xml_document doc;
	if( !doc.load_file( fs::u8path( path ).c_str() ) )
		return false;
	pugi::xml_node root = doc.child( "AudioLink" );
	if( !root )
		return false;

	c      = Config();
	c.name = root.attribute( "name" ).as_string( c.name.c_str() );

	pugi::xml_node osc = root.child( "Osc" );
	c.host = osc.attribute( "host" ).as_string( c.host.c_str() );
	c.port = osc.attribute( "port" ).as_int( c.port );

	pugi::xml_node bands = root.child( "Bands" );
	ReadBand( bands, "Kick", c.kick );
	ReadBand( bands, "Bass", c.bass );
	ReadBand( bands, "Hats", c.hats );
	ReadBand( bands, "Lead", c.lead );
	c.gateDb    = bands.attribute( "gateDb" ).as_float( c.gateDb );
	c.dynamicDb = bands.attribute( "dynamicDb" ).as_float( c.dynamicDb );

	pugi::xml_node tempo = root.child( "Tempo" );
	c.minBpm         = tempo.attribute( "minBpm" ).as_float( c.minBpm );
	c.maxBpm         = tempo.attribute( "maxBpm" ).as_float( c.maxBpm );
	c.anticipationMs = tempo.attribute( "anticipationMs" ).as_float( c.anticipationMs );
	c.sendTempo      = tempo.attribute( "send" ).as_bool( c.sendTempo );
	c.tempoAddress   = tempo.attribute( "address" ).as_string( c.tempoAddress.c_str() );
	c.resyncAddress  = tempo.attribute( "resyncAddress" ).as_string( c.resyncAddress.c_str() );

	pugi::xml_node scenes = root.child( "Scenes" );
	c.breakdownBeats    = scenes.attribute( "breakdownBeats" ).as_float( c.breakdownBeats );
	c.minBreakdownBeats = scenes.attribute( "minBreakdownBeats" ).as_float( c.minBreakdownBeats );
	c.maxFlashPerSec    = scenes.attribute( "maxFlashPerSec" ).as_float( c.maxFlashPerSec );
	for( int s = 0; s < SCENE_COUNT; ++s )
		c.sceneAddress[ s ] = scenes.attribute( ( std::string( SCENE_KEYS[ s ] ) + "Address" ).c_str() ).as_string();

	for( pugi::xml_node n : root.child( "Outputs" ).children( "Output" ) )
	{
		Output o;
		o.name      = n.attribute( "name" ).as_string( o.name.c_str() );
		o.enabled   = n.attribute( "enabled" ).as_bool( o.enabled );
		o.address   = n.attribute( "address" ).as_string( o.address.c_str() );
		o.source    = ReadEnum( n.attribute( "source" ), SOURCE_KEYS, o.source );
		o.mode      = ReadEnum( n.attribute( "mode" ), MODE_KEYS, o.mode );
		o.custom    = { n.attribute( "customLow" ).as_float( o.custom.lowHz ), n.attribute( "customHigh" ).as_float( o.custom.highHz ) };
		o.minValue  = n.attribute( "min" ).as_float( o.minValue );
		o.maxValue  = n.attribute( "max" ).as_float( o.maxValue );
		o.attackMs  = n.attribute( "attackMs" ).as_float( o.attackMs );
		o.releaseMs = n.attribute( "releaseMs" ).as_float( o.releaseMs );
		o.curve     = n.attribute( "curve" ).as_float( o.curve );
		o.everyN    = n.attribute( "everyN" ).as_int( o.everyN );
		o.steps     = n.attribute( "steps" ).as_int( o.steps );
		for( int s = 0; s < SCENE_COUNT; ++s )
			o.scene[ s ] = n.attribute( SCENE_KEYS[ s ] ).as_float( o.scene[ s ] );
		c.outputs.push_back( o );
	}
	return true;
}

std::string DataDir()
{
	fs::path documents;
#ifdef _WIN32
	// Documents may be redirected to another drive: ask the shell rather than guessing.
	PWSTR path = nullptr;
	if( SUCCEEDED( SHGetKnownFolderPath( FOLDERID_Documents, 0, nullptr, &path ) ) )
		documents = path;
	CoTaskMemFree( path );
#else
	if( const char* home = getenv( "HOME" ) )
		documents = fs::path( home ) / "Documents";
#endif
	fs::path dir = documents / "Tahua" / "AudioLink";
	std::error_code ec;
	fs::create_directories( dir, ec );
	return dir.u8string();
}

std::string PresetPath( int slot )
{
	return ( fs::u8path( DataDir() ) / ( "preset" + std::to_string( slot ) + ".xml" ) ).u8string();
}

std::string NewRecordingPath()
{
	char stamp[ 32 ];
	std::time_t now = std::time( nullptr );
	std::strftime( stamp, sizeof( stamp ), "%Y%m%d-%H%M%S", std::localtime( &now ) );
	fs::path dir = fs::u8path( DataDir() ) / "recordings";
	std::error_code ec;
	fs::create_directories( dir, ec );
	return ( dir / ( std::string( "rec-" ) + stamp + ".taf" ) ).u8string();
}

}//End namespace audiolink
