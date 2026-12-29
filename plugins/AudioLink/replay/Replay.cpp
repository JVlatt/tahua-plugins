// AudioLinkReplay <file.taf>   replays a recording made with the plugin's Record button
// AudioLinkReplay --synth [bpm] replays a synthetic psytrance track:
//   20 bars of kick + rolling bass + offbeat hats, 8 bars of breakdown (pad only), 20 bars of drop.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <algorithm>
#include <chrono>
#include <thread>
#include <vector>
#include "Engine.h"
#include "Spectrogram.h"
#include "Synth.h"

using namespace audiolink;

int main( int argc, char** argv )
{
	if( argc < 2 )
	{
		std::printf( "usage: AudioLinkReplay <file.taf> | --synth [bpm] [minBpm maxBpm] | --devices | --capture [name] [out]\n" );
		return 1;
	}
	if( std::string( argv[ 1 ] ) == "--devices" )
	{
		for( const AudioDevice& d : AudioCapture::List() )
			std::printf( "%s  %s\n", d.output ? "sortie" : "entree", d.name.c_str() );
		return 0;
	}
	// --capture [name] [out]: listens 5 s to a device ("out" = output, in loopback).
	if( std::string( argv[ 1 ] ) == "--capture" )
	{
		AudioDevice device;
		device.name   = argc > 2 ? argv[ 2 ] : "";
		device.output = argc > 3 && std::string( argv[ 3 ] ) == "out";
		AudioCapture capture;
		capture.Start( device );
		const double start = Now();
		int spectra        = 0;
		float peak         = 0.0f;
		double latency     = 0.0;
		std::vector< SpectrumFrame > frames;
		while( Now() - start < 5.0 )
		{
			std::this_thread::sleep_for( std::chrono::milliseconds( 50 ) );
			frames.clear();
			capture.Pull( frames );
			for( const SpectrumFrame& f : frames )
			{
				for( float m : f.magnitudes )
					peak = std::max( peak, m );
				latency = std::max( latency, Now() - f.time );
			}
			spectra += (int)frames.size();
		}
		std::printf( "%s\n%d spectra in 5 s, peak %.1f dB, max age %.0f ms\n", capture.Status().c_str(), spectra,
		             20.0f * std::log10( std::max( peak, 1e-7f ) ), latency * 1000.0 );
		return 0;
	}
	Engine engine;
	// AL_OSC=<port>: really send the OSC messages to 127.0.0.1:<port>.
	engine.EnableOsc( getenv( "AL_OSC" ) != nullptr );
	if( getenv( "AL_OSC" ) )
	{
		Config config = engine.GetConfig();
		config.port   = std::atoi( getenv( "AL_OSC" ) );
		engine.SetConfig( config );
	}
	Macros macros;
	// AL_OUTPUTS=1: adds an "Intensité" output and an "all kicks" pulse, printed each second.
	const bool printOutputs = getenv( "AL_OUTPUTS" ) != nullptr;
	if( printOutputs )
	{
		Config config = engine.GetConfig();
		Output intensity;
		intensity.source    = Source::Intensity;
		intensity.mode      = Mode::Follow;
		intensity.attackMs  = 300.0f;
		intensity.releaseMs = 1500.0f;
		const float levels[ SCENE_COUNT ] = { 0.1f, 0.5f, 1.0f };
		std::copy( levels, levels + SCENE_COUNT, intensity.scene );
		Output all;
		all.source = Source::AllKicks;
		all.mode   = Mode::Pulse;
		config.outputs.push_back( intensity );
		config.outputs.push_back( all );
		engine.SetConfig( config );
	}
	int allKicksSecond = 0;
	int percsOnsets    = 0;
	double percsFlux = 0.0, percsFlux2 = 0.0;

	// Three sources: the synthetic sound, a WAV file (both go through the kick detector and
	// the FFT, like the plugin), or a .taf recording of spectra (no sound: FFT kick fallback).
	const std::string input = argv[ 1 ];
	const bool synthetic    = input == "--synth";
	const bool wavInput     = input.size() > 4 && ( input.substr( input.size() - 4 ) == ".wav" || input.substr( input.size() - 4 ) == ".WAV" );
	Synth synth;
	RecordingReader reader;
	std::vector< float > wav;
	int wavRate = 0;
	if( synthetic )
	{
		if( argc > 2 )
			synth.bpm = (float)std::atof( argv[ 2 ] );
	}
	else if( wavInput ? !ReadWav( input, wav, wavRate ) : !reader.Open( input ) )
	{
		std::printf( "cannot read %s\n", argv[ 1 ] );
		return 1;
	}
	const int audioRate = synthetic ? (int)synth.sampleRate : wavRate;
	if( wavInput )// where the music starts, to line up timecodes noted from the track start
		for( size_t i = 0; i < wav.size(); ++i )
			if( std::abs( wav[ i ] ) > 0.01f )
			{
				std::printf( "first sound at %.3f s\n", i / (double)wavRate );
				break;
			}
	const long long audioEnd = synthetic ? (long long)( 192.0 * 60.0 / synth.bpm * synth.sampleRate ) : (long long)wav.size();
	long long audioPosition  = 0;
	SpectrumBuilder builder;
	std::vector< float > block;
	std::vector< KickHit > lastHits;// kick attacks found in the last block of sound
	if( argc > 4 || ( !synthetic && argc > 3 ) )// optional BPM search range
	{
		Config config = engine.GetConfig();
		config.minBpm = (float)std::atof( argv[ argc - 2 ] );
		config.maxBpm = (float)std::atof( argv[ argc - 1 ] );
		engine.SetConfig( config );
	}

	const double debugFrom = getenv( "AL_DEBUG" ) ? std::atof( getenv( "AL_DEBUG" ) ) : -1.0;
	const double debugLength = getenv( "AL_DEBUG_LEN" ) ? std::atof( getenv( "AL_DEBUG_LEN" ) ) : 2.0;
	// AL_IMAGE=<from>,<to>,<file.bmp>: spectrogram of that stretch with the detections on top.
	std::unique_ptr< Spectrogram > image;
	if( const char* spec = getenv( "AL_IMAGE" ) )
	{
		double from = 0.0, to = 0.0;
		char file[ 512 ] = {};
		if( std::sscanf( spec, "%lf,%lf,%511s", &from, &to, file ) == 3 )
			image = std::make_unique< Spectrogram >( from, to, file );
	}
	std::vector< float > mags;
	double time      = 0.0;
	double nextPrint = 1.0;
	int kicks = 0, beats = 0, kicksTotal = 0;
	int lastScene = -1;
	double levels[ BAND_COUNT ] = {};
	double forceSum = 0.0, kindForce[ 3 ] = {};
	int forceCount = 0, muffledCount = 0, kindCount[ 3 ] = {}, kindMuffled[ 3 ] = {};
	int levelFrames             = 0;
	const Analyzer& a = engine.GetAnalyzer();
	std::printf( "   t    BPM   conf  lock  scene      kicks/s beats/s\n" );
	while( true )
	{
		if( synthetic || wavInput )
		{
			// One hop of sound at a time, as the capture thread delivers it.
			if( audioPosition >= audioEnd )
				break;
			const int count = (int)std::min< long long >( SpectrumBuilder::HOP, audioEnd - audioPosition );
			block.clear();
			if( synthetic )
				synth.Render( audioPosition, count, block );
			else
				block.assign( wav.begin() + audioPosition, wav.begin() + audioPosition + count );
			audioPosition += count;
			time = ( audioPosition - 1 ) / (double)audioRate;
			std::vector< SpectrumFrame > frames;
			builder.Push( block.data(), count, time, audioRate, frames );
			lastHits.clear();
			for( const SpectrumFrame& f : frames )
				lastHits.insert( lastHits.end(), f.kicks.begin(), f.kicks.end() );
			engine.Process( time, frames, audioRate, macros );
		}
		else
		{
			if( !reader.Next( time, mags ) )
				break;
			std::vector< SpectrumFrame > frames{ { time, mags } };
			engine.Process( time, frames, reader.sampleRate, macros );
		}

		kicks += a.events.band[ BAND_KICK ] ? 1 : 0;
		if( a.events.kickForce > 0.0f )
		{
			forceSum += a.events.kickForce;
			++forceCount;
			muffledCount += a.events.kickMuffled ? 1 : 0;
			if( synthetic )// by what the synthetic kick really is: 0 full, 1 soft intro, 2 muffled
			{
				const int kind = synth.KickMuffled( time ) ? 2 : synth.KickLevel( time ) < 0.9f ? 1 : 0;
				kindForce[ kind ] += a.events.kickForce;
				++kindCount[ kind ];
				kindMuffled[ kind ] += a.events.kickMuffled ? 1 : 0;
			}
		}
		for( int b = 0; b < BAND_COUNT; ++b )// mean band levels, printed each second
			levels[ b ] += a.bands[ b ].db;
		++levelFrames;
		// With sound: every attack the kick detector found, and the force of the kick accepted.
		if( debugFrom >= 0.0 && time > debugFrom && time < debugFrom + debugLength )
			for( const KickHit& h : lastHits )
			{
				const double position = a.BeatPosition( h.time );
				std::printf( "  hit %.3f  phase %.2f  attack %5.1f  sub %6.1f  punch %6.1f  click %6.1f   %s\n", h.time,
				             position - std::floor( position ), h.attack, h.sub, h.punch, h.click,
				             a.events.kickForce > 0.0f ? "kick" : "-" );
			}
		// AL_DEBUG=<seconds> [AL_DEBUG_LEN=<seconds>, 2 by default]: list the kick-band onsets from there.
		if( debugFrom >= 0.0 && a.bands[ BAND_KICK ].onset && time > debugFrom && time < debugFrom + debugLength )
		{
			const double position = a.BeatPosition( time );
			std::printf( "  onset %.3f  phase %.2f  flux %5.1f  thr %5.1f  kick %.2f  bass %.2f  %s\n", time,
			             position - std::floor( position ), a.bands[ BAND_KICK ].flux, a.bands[ BAND_KICK ].threshold,
			             a.bands[ BAND_KICK ].norm, a.bands[ BAND_BASS ].norm, a.events.band[ BAND_KICK ] ? "kick" : "rejected" );
		}
		if( image && image->Covers( time ) )
			image->Add( time, a.spectrumDb, a.binHz, a.events.band[ BAND_KICK ], (int)a.scene );
		kicksTotal += a.events.band[ BAND_KICK ] ? 1 : 0;
		allKicksSecond += a.events.anyKick ? 1 : 0;
		percsOnsets += a.bands[ BAND_HATS ].onset ? 1 : 0;
		percsFlux += a.bands[ BAND_HATS ].flux;
		percsFlux2 += a.bands[ BAND_HATS ].flux * a.bands[ BAND_HATS ].flux;
		beats += a.events.beat ? 1 : 0;
		if( (int)a.scene != lastScene )// entered, or resumed after a break
		{
			lastScene = (int)a.scene;
			std::printf( "%6.2f  --> %s%s\n", time, SceneName( (Scene)lastScene ), a.events.resync ? " (resync)" : "" );
		}
		if( time >= nextPrint )
		{
			std::printf( "%6.1f %6.1f  %4.2f  %s  %-10s %3d     %3d    dB energy %5.1f kick %5.1f bass %5.1f hats %5.1f"
			             "    force %.2f muffled %d\n",
			             time, a.bpm, a.confidence, a.locked ? "yes" : " no", SceneName( a.scene ), kicks, beats,
			             levels[ BAND_ENERGY ] / levelFrames, levels[ BAND_KICK ] / levelFrames, levels[ BAND_BASS ] / levelFrames,
			             levels[ BAND_HATS ] / levelFrames, forceCount ? forceSum / forceCount : 0.0, muffledCount );
			if( printOutputs )
			{
				const std::vector< float > values = engine.OutputValues();
				std::printf( "        intensité %.2f   tous les kicks %d\n", values[ values.size() - 2 ], allKicksSecond );
			}
			if( getenv( "AL_PERCS" ) )// AL_PERCS=1: percussion attacks, mean and spread of the highs' movement
				std::printf( "        percs onsets %d  flux %.2f  dev %.2f\n", percsOnsets, percsFlux / levelFrames,
				             std::sqrt( std::max( 0.0, percsFlux2 / levelFrames - percsFlux * percsFlux / levelFrames / levelFrames ) ) );
			percsOnsets = 0;
			percsFlux = percsFlux2 = 0.0;
			allKicksSecond = 0;
			for( double& level : levels )
				level = 0.0;
			levelFrames = 0;
			forceSum    = 0.0;
			forceCount = muffledCount = 0;
			kicks = beats = 0;
			nextPrint += 1.0;
		}
	}
	if( image )
		std::printf( image->Write() ? "image written\n" : "image not written\n" );
	std::printf( "kicks accepted: %d\n", kicksTotal );
	if( synthetic )
	{
		std::printf( "expected: 160 kicks, breakdown at %.2f s, drop at %.2f s\n", 87.0 * 60.0 / synth.bpm, 112.0 * 60.0 / synth.bpm );
		const char* const kinds[ 3 ] = { "full kick (1.0)", "soft intro kick (0.5)", "muffled kick (0.7, no click)" };
		for( int k = 0; k < 3; ++k )
			std::printf( "%-30s %3d kicks, mean force %.2f, muffled %d\n", kinds[ k ], kindCount[ k ],
			             kindCount[ k ] ? kindForce[ k ] / kindCount[ k ] : 0.0, kindMuffled[ k ] );
	}
	return 0;
}
