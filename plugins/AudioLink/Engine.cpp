#include "Engine.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <pugixml.hpp>

namespace audiolink
{

static float Fraction( double x )
{
	return (float)( x - std::floor( x ) );
}

static void Merge( FrameEvents& into, const FrameEvents& e )
{
	for( int b = 0; b < BAND_COUNT; ++b )
		into.band[ b ] = into.band[ b ] || e.band[ b ];
	into.beat   = into.beat || e.beat;
	into.bar    = into.bar || e.bar;
	into.resync = into.resync || e.resync;
	if( e.kickForce > 0.0f )
	{
		into.kickForce   = e.kickForce;
		into.kickMuffled = e.kickMuffled;
	}
	if( e.sceneEntered >= 0 )
		into.sceneEntered = e.sceneEntered;
	if( e.anyKick )// one hit per frame at most (60 ms between two): its force is the kick's
	{
		into.anyKick  = true;
		into.hitForce = e.hitForce;
	}
}

void Engine::ProcessCapture( const Macros& newMacros )
{
	std::vector< SpectrumFrame > frames;
	int sampleRate;
	{
		std::lock_guard< std::mutex > lock( mutex );
		if( !captureStarted )// started on the first render, not when Resolume merely loads the plugin
		{
			captureStarted = true;
			capture.Start( device );
		}
		capture.Pull( frames );
		sampleRate = capture.SampleRate();
	}
	Process( Now(), frames, sampleRate, newMacros );
}

void Engine::Process( double time, std::vector< SpectrumFrame >& frames, int sampleRate, const Macros& newMacros )
{
	std::lock_guard< std::mutex > lock( mutex );
	const float dt = lastTime < 0.0 ? 0.0f : (float)std::clamp( time - lastTime, 0.0, 0.5 );
	lastTime       = time;
	macros         = newMacros;

	// Every spectrum that arrived since the last video frame goes through the analysis, at
	// its own time; the outputs then react once, to all of their events.
	FrameEvents merged;
	for( OutputState& state : states )
		state.customOnset = false;
	for( const SpectrumFrame& frame : frames )
	{
		const int count = (int)frame.magnitudes.size();
		analyzer.Process( frame.time, frame.magnitudes.data(), count, (float)sampleRate, config, macros,
		                  frame.hasKicks ? &frame.kicks : nullptr );
		Merge( merged, analyzer.events );
		const float audioDt = (float)std::clamp( frame.time - lastAudio, 0.0, 0.5 );
		lastAudio           = frame.time;
		for( size_t i = 0; i < config.outputs.size(); ++i )
			if( config.outputs[ i ].source == Source::Custom )
			{
				OutputState& state = states[ i ];
				state.band.Process( analyzer.spectrumDb, analyzer.binHz, config.outputs[ i ].custom, config, macros.sensitivity,
				                    frame.time, audioDt, 0.1f, analyzer.Calibrating( frame.time ) );
				state.customOnset = state.customOnset || state.band.onset;
			}

		if( wantRecording )
		{
			if( !recorder.IsOpen() )
			{
				recordingPath  = NewRecordingPath();
				recordingStart = frame.time;
				if( !recorder.Open( recordingPath, sampleRate, count ) )
					wantRecording = false;
				else if( !frame.samples.empty() )// the sound too, next to the spectra
					wav.Open( recordingPath.substr( 0, recordingPath.size() - 4 ) + ".wav", sampleRate );
			}
			recorder.Write( frame.time - recordingStart, analyzer.spectrumDb );
			wav.Write( frame.samples );
		}
	}
	analyzer.Process( time, nullptr, 0, (float)sampleRate, config, macros );// clock and scenes up to now
	Merge( merged, analyzer.events );
	analyzer.events = merged;
	if( merged.kickForce > 0.0f )
	{
		lastKickForce   = merged.kickForce;
		lastKickMuffled = merged.kickMuffled;
	}
	if( merged.anyKick )
		lastAnyKickForce = merged.hitForce;

	lastProcessWall        = std::chrono::steady_clock::now();
	diagnostics.sampleRate = sampleRate;
	if( !frames.empty() )
	{
		diagnostics.fftBins = (int)frames.back().magnitudes.size();
		diagnostics.fftMax  = 0.0f;
		for( float m : frames.back().magnitudes )
			diagnostics.fftMax = std::max( diagnostics.fftMax, m );
	}
	++framesCounted;
	audioCounted += (int)frames.size();
	if( time - rateStart >= 1.0 )
	{
		diagnostics.renderRate = (float)( framesCounted / ( time - rateStart ) );
		diagnostics.audioRate  = (float)( audioCounted / ( time - rateStart ) );
		framesCounted = audioCounted = 0;
		rateStart                    = time;
	}

	if( !macros.freeze )
		UpdateOutputs( time, dt );
	SendOsc( time );

	HistoryFrame frame = {};
	frame.time         = time;
	for( int b = 0; b < BAND_COUNT; ++b )
		frame.band[ b ] = analyzer.bands[ b ].norm;
	for( size_t i = 0; i < states.size() && i < MAX_PLOTTED_OUTPUTS; ++i )
		frame.output[ i ] = states[ i ].shown;
	frame.scene = (int8_t)analyzer.scene;
	history.push_back( frame );
	while( !history.empty() && time - history.front().time > HISTORY_SECONDS )
		history.pop_front();

	const FrameEvents& events = analyzer.events;
	if( events.band[ BAND_KICK ] )
		markers.push_back( { time, MARKER_KICK, events.kickForce, events.kickMuffled } );
	if( events.band[ BAND_HATS ] )
		markers.push_back( { time, MARKER_HAT } );
	if( events.beat )
		markers.push_back( { time, events.bar ? MARKER_BAR : MARKER_BEAT } );
	while( !markers.empty() && time - markers.front().time > HISTORY_SECONDS )
		markers.pop_front();
}

void Engine::UpdateOutputs( double time, float dt )
{
	const FrameEvents& events = analyzer.events;
	const double ahead        = time + config.anticipationMs / 1000.0;
	const double position     = analyzer.BeatPosition( ahead );
	const int scene           = (int)analyzer.scene;

	for( size_t i = 0; i < config.outputs.size(); ++i )
	{
		const Output& o    = config.outputs[ i ];
		OutputState& state = states[ i ];

		float source = 0.0f;
		bool event   = false;
		switch( o.source )
		{
		case Source::Energy:
		case Source::Kick:
		case Source::Bass:
		case Source::Hats:
		case Source::Lead:
		{
			const int band = o.source == Source::Energy ? BAND_ENERGY
			                 : o.source == Source::Kick ? BAND_KICK
			                 : o.source == Source::Bass ? BAND_BASS
			                 : o.source == Source::Hats ? BAND_HATS
			                                            : BAND_LEAD;
			source         = analyzer.bands[ band ].norm;
			event          = events.band[ band ];
			break;
		}
		case Source::KickForce:// held between kicks; a Pulse flashes as strong as the kick
			source = lastKickForce;
			event  = events.band[ BAND_KICK ];
			break;
		case Source::AllKicks:// every hit, rolls included; a Pulse flashes as strong as the hit
			source = lastAnyKickForce;
			event  = events.anyKick;
			break;
		case Source::Custom:
			source = state.band.norm;
			event  = state.customOnset;
			break;
		case Source::Beat:
			event = events.beat;
			break;
		case Source::BeatPhase:
			source = Fraction( position );
			event  = events.beat;
			break;
		case Source::BarPhase:
			source = Fraction( position / 4.0 );
			event  = events.bar;
			break;
		case Source::Calm:
		case Source::Groove:
		case Source::Build:
		{
			// The tier sources follow the tiers' order.
			const int gate = (int)o.source - (int)Source::Calm;
			source         = scene == gate ? 1.0f : 0.0f;
			event          = events.sceneEntered == gate;
			break;
		}
		case Source::Intensity:// the per-tier values are the levels; Follow smooths the steps
			source = o.scene[ scene ];
			event  = events.sceneEntered >= 0;
			break;
		default:
			break;
		}

		// One event out of N. For beats, count from the bar start so "every 4" lands on beat 1.
		bool fire = state.test;
		if( event )
		{
			const int n = std::max( 1, o.everyN );
			if( o.source == Source::Beat || o.source == Source::BeatPhase )
				fire = fire || ( ( (long long)std::llround( position ) % n ) + n ) % n == 0;
			else
				fire = fire || ++state.count % n == 0;
		}
		state.test = false;

		const float sceneGain = o.source == Source::Intensity ? 1.0f : o.scene[ scene ];// Intensity: already the level
		float shown           = 0.0f;
		switch( o.mode )
		{
		case Mode::Follow:
		{
			const float tau = ( source > state.value ? o.attackMs : o.releaseMs ) / 1000.0f;
			state.value += ( source - state.value ) * ( 1.0f - std::exp( -dt / std::max( tau, 1e-4f ) ) );
			shown = std::pow( std::clamp( state.value, 0.0f, 1.0f ), o.curve ) * sceneGain * macros.intensity;
			break;
		}
		case Mode::Pulse:
		{
			// Anti-strobe: never more than maxFlashPerSec flashes per second.
			const double minGap = 1.0 / std::max( 0.5f, config.maxFlashPerSec );
			if( fire && time - state.lastPulse >= minGap )
			{
				state.value     = o.source == Source::KickForce ? lastKickForce : o.source == Source::AllKicks ? lastAnyKickForce : 1.0f;
				state.lastPulse = time;
			}
			else
				state.value *= std::exp( -dt / std::max( o.releaseMs / 3000.0f, 1e-4f ) );
			shown = std::pow( state.value, o.curve ) * sceneGain * macros.intensity;
			break;
		}
		case Mode::Step:
		{
			const int steps = std::max( 1, o.steps );
			if( fire && sceneGain > 0.0f )
				state.step = ( state.step + 1 ) % steps;
			state.value = steps > 1 ? (float)state.step / ( steps - 1 ) : 0.0f;
			shown       = state.value;
			break;
		}
		default:
			break;
		}
		state.shown = std::clamp( shown, 0.0f, 1.0f );
	}
}

void Engine::SendOsc( double time )
{
	if( !oscEnabled )
		return;
	osc.SetTarget( config.host, config.port );
	for( const std::string& address : releaseNextFrame )
		osc.SendInt( address, 0 );
	releaseNextFrame.clear();
	if( macros.bypass || macros.freeze )
		return;

	for( size_t i = 0; i < config.outputs.size(); ++i )
	{
		const Output& o    = config.outputs[ i ];
		OutputState& state = states[ i ];
		const float value  = o.minValue + ( o.maxValue - o.minValue ) * state.shown;
		if( o.enabled && std::abs( value - state.sent ) > 0.0005f )
		{
			osc.SendFloat( o.address, value );
			state.sent = value;
		}
	}

	const FrameEvents& events = analyzer.events;
	auto trigger              = [ & ]( const std::string& address ) {
        if( address.empty() )
            return;
        osc.SendInt( address, 1 );
        releaseNextFrame.push_back( address );
	};
	if( events.sceneEntered >= 0 )
		trigger( config.sceneAddress[ events.sceneEntered ] );
	if( config.sendTempo )
	{
		if( events.resync )
			trigger( config.resyncAddress );
		// Resolume's tempo parameter (20..500 BPM) takes a normalized 0..1 value over OSC.
		if( analyzer.locked && std::abs( analyzer.bpm - sentBpm ) >= 0.2f && time - lastTempoSend >= 1.0 )
		{
			osc.SendFloat( config.tempoAddress, ( analyzer.bpm - 20.0f ) / 480.0f );
			sentBpm       = analyzer.bpm;
			lastTempoSend = time;
		}
	}
}

void Engine::LoadPreset( int newSlot )
{
	Config loaded;
	const std::string path = PresetPath( newSlot );
	const bool found       = LoadConfig( path, loaded );
	if( !found )
		loaded = DefaultConfig();
	{
		std::lock_guard< std::mutex > lock( mutex );
		slot = newSlot;
	}
	SetConfig( loaded );
	if( !found )
		SaveConfig( path, loaded );// so the file exists and can be edited / copied
}

bool Engine::SavePreset()
{
	std::lock_guard< std::mutex > lock( mutex );
	return SaveConfig( PresetPath( slot ), config );
}

int Engine::PresetSlot() const
{
	std::lock_guard< std::mutex > lock( mutex );
	return slot;
}

Config Engine::GetConfig() const
{
	std::lock_guard< std::mutex > lock( mutex );
	return config;
}

void Engine::SetConfig( const Config& newConfig )
{
	std::lock_guard< std::mutex > lock( mutex );
	config = newConfig;
	states.resize( config.outputs.size() );
}

Snapshot Engine::GetSnapshot() const
{
	std::lock_guard< std::mutex > lock( mutex );
	Snapshot s;
	s.time       = lastTime;
	s.spectrumDb = analyzer.spectrumDb;
	s.binHz      = analyzer.binHz;
	for( int b = 0; b < BAND_COUNT; ++b )
	{
		s.bandDb[ b ]   = analyzer.bands[ b ].db;
		s.bandNorm[ b ] = analyzer.bands[ b ].norm;
	}
	s.bpm          = analyzer.bpm;
	s.confidence   = analyzer.confidence;
	s.locked       = analyzer.locked;
	s.hasTempo     = analyzer.HasTempo();
	s.beatPosition = analyzer.BeatPosition( lastTime + config.anticipationMs / 1000.0 );
	s.scene        = analyzer.scene;
	s.sceneStart   = analyzer.sceneStart;
	s.history.assign( history.begin(), history.end() );
	s.markers.assign( markers.begin(), markers.end() );
	for( const OutputState& state : states )
		s.outputs.push_back( state.shown );
	s.audio            = lastTime - lastAudio < 1.0;
	s.kickForce        = lastKickForce;
	s.kickMuffled      = lastKickMuffled;
	s.recording        = wantRecording;
	s.recordingPath    = recordingPath;
	s.recordingSeconds = recorder.IsOpen() ? lastTime - recordingStart : 0.0;
	s.calibrating      = analyzer.Calibrating( lastTime );
	s.presetSlot       = slot;
	s.macros           = macros;
	s.diagnostics      = DiagnosticsLocked();
	return s;
}

Diagnostics Engine::GetDiagnostics() const
{
	std::lock_guard< std::mutex > lock( mutex );
	return DiagnosticsLocked();
}

Diagnostics Engine::DiagnosticsLocked() const
{
	Diagnostics d = diagnostics;
	d.status      = captureStarted ? capture.Status() : "Démarre au premier rendu dans Resolume";
	d.rendered    = framesCounted + diagnostics.renderRate > 0.0f &&
	             std::chrono::steady_clock::now() - lastProcessWall < std::chrono::milliseconds( 500 );
	return d;
}

void Engine::Tap()
{
	std::lock_guard< std::mutex > lock( mutex );
	analyzer.requests.tap = true;
}

void Engine::ForceDrop()
{
	std::lock_guard< std::mutex > lock( mutex );
	analyzer.requests.drop = true;
}

void Engine::ForceBreakdown()
{
	std::lock_guard< std::mutex > lock( mutex );
	analyzer.requests.breakdown = true;
}

void Engine::Calibrate()
{
	std::lock_guard< std::mutex > lock( mutex );
	analyzer.Calibrate( lastTime );
	for( OutputState& state : states )
		state.band.Reset();
}

void Engine::SetRecording( bool on )
{
	std::lock_guard< std::mutex > lock( mutex );
	wantRecording = on;
	if( !on )
		recorder.Close();
		wav.Close();
}

void Engine::TestOutput( int index )
{
	std::lock_guard< std::mutex > lock( mutex );
	if( index >= 0 && index < (int)states.size() )
		states[ index ].test = true;
}

void Engine::EnableOsc( bool enabled )
{
	std::lock_guard< std::mutex > lock( mutex );
	oscEnabled = enabled;
}


// The audio device is a property of the machine, not of a preset: Documents/Tahua/AudioLink/audio.xml.
static std::string DevicePath()
{
	return ( std::filesystem::u8path( DataDir() ) / "audio.xml" ).u8string();
}

Engine::Engine()
{
	pugi::xml_document doc;
	if( doc.load_file( std::filesystem::u8path( DevicePath() ).c_str() ) )
	{
		pugi::xml_node node = doc.child( "Audio" );
		device.name         = node.attribute( "device" ).as_string();
		device.output       = node.attribute( "output" ).as_bool();
	}
}

std::vector< AudioDevice > Engine::ListDevices()
{
	return AudioCapture::List();
}

AudioDevice Engine::GetDevice() const
{
	std::lock_guard< std::mutex > lock( mutex );
	return device;
}

void Engine::SetDevice( const AudioDevice& newDevice )
{
	std::lock_guard< std::mutex > lock( mutex );
	device = newDevice;
	if( captureStarted )
		capture.Start( device );
	pugi::xml_document doc;
	pugi::xml_node node = doc.append_child( "Audio" );
	node.append_attribute( "device" ).set_value( device.name.c_str() );
	node.append_attribute( "output" ).set_value( device.output );
	doc.save_file( std::filesystem::u8path( DevicePath() ).c_str() );
}

std::vector< float > Engine::OutputValues() const
{
	std::lock_guard< std::mutex > lock( mutex );
	std::vector< float > values;
	for( const OutputState& state : states )
		values.push_back( state.shown );
	return values;
}

}//End namespace audiolink
