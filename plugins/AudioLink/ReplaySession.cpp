#include "ReplaySession.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include "Recording.h"
#include "Spectrum.h"
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <mmsystem.h>
#pragma comment( lib, "winmm.lib" )
#endif

namespace fs = std::filesystem;

namespace audiolink
{
static constexpr double SPECTRUM_LOW  = 20.0;
static constexpr double SPECTRUM_HIGH = 20000.0;

ReplaySession::~ReplaySession()
{
	cancel = true;
	if( worker.joinable() )
		worker.join();
	StopSound();
}

std::vector< std::string > ReplaySession::ListRecordings()
{
	std::vector< std::pair< fs::file_time_type, std::string > > found;
	std::error_code ec;
	const fs::path dir = fs::u8path( DataDir() ) / "recordings";
	for( const fs::directory_entry& entry : fs::directory_iterator( dir, ec ) )
	{
		const fs::path p        = entry.path();
		const std::string ext   = p.extension().u8string();
		const bool hiddenByWave = ext == ".taf" && fs::exists( fs::path( p ).replace_extension( ".wav" ) );
		if( ( ext == ".wav" || ext == ".taf" ) && !hiddenByWave )
			found.push_back( { entry.last_write_time( ec ), p.u8string() } );
	}
	std::sort( found.begin(), found.end(), []( const auto& a, const auto& b ) { return a.first > b.first; } );
	std::vector< std::string > paths;
	for( const auto& f : found )
		paths.push_back( f.second );
	return paths;
}

void ReplaySession::Load( const std::string& file, const Config& config )
{
	cancel = true;
	if( worker.joinable() )
		worker.join();
	StopSound();
	{
		std::lock_guard< std::mutex > lock( mutex );
		ready = false;
		error.clear();
		path = file;
		points.clear();
		markers.clear();
		overview.clear();
		sound.clear();
	}
	playing  = false;
	pausedAt = 0.0;
	cancel   = false;
	busy     = true;
	progress = 0.0f;
	worker   = std::thread( [ this, file, config ] { Analyse( file, config ); } );
}

// Runs the whole recording through an engine of its own (no OSC), like the plugin would
// have heard it, and keeps the state after each spectrum.
void ReplaySession::Analyse( std::string file, Config config )
{
	Engine engine;
	engine.EnableOsc( false );
	engine.SetConfig( config );
	const Macros macros;
	const Analyzer& a = engine.GetAnalyzer();

	std::vector< float > hz( REPLAY_SPECTRUM_BINS );
	for( int i = 0; i < REPLAY_SPECTRUM_BINS; ++i )
		hz[ i ] = (float)( SPECTRUM_LOW * std::pow( SPECTRUM_HIGH / SPECTRUM_LOW, ( i + 0.5 ) / REPLAY_SPECTRUM_BINS ) );

	std::vector< ReplayPoint > found;
	std::vector< Marker > marks;
	std::vector< int16_t > mono16;
	int rate = 0;

	auto keep = [ & ]( double time ) {
		ReplayPoint p = {};
		p.time        = time;
		p.bpm         = a.bpm;
		p.confidence  = a.confidence;
		p.locked      = a.locked;
		p.hasTempo    = a.HasTempo();
		p.beatPosition = a.BeatPosition( time + config.anticipationMs / 1000.0 );
		p.scene       = (int8_t)a.scene;
		p.sceneStart  = a.sceneStart;
		for( int b = 0; b < BAND_COUNT; ++b )
		{
			p.bandDb[ b ]   = a.bands[ b ].db;
			p.bandNorm[ b ] = a.bands[ b ].norm;
		}
		const std::vector< float > outputs = engine.OutputValues();
		for( size_t i = 0; i < outputs.size() && i < MAX_PLOTTED_OUTPUTS; ++i )
			p.outputs[ i ] = outputs[ i ];
		p.kickForce   = engine.LastKickForce();
		p.kickMuffled = engine.LastKickMuffled();
		// Spectrum on log-spaced bins: the loudest original bin in each.
		for( int i = 0; i < REPLAY_SPECTRUM_BINS && a.binHz > 0.0f; ++i )
		{
			const double low  = SPECTRUM_LOW * std::pow( SPECTRUM_HIGH / SPECTRUM_LOW, (double)i / REPLAY_SPECTRUM_BINS );
			const double high = SPECTRUM_LOW * std::pow( SPECTRUM_HIGH / SPECTRUM_LOW, (double)( i + 1 ) / REPLAY_SPECTRUM_BINS );
			const int count   = (int)a.spectrumDb.size();
			int first         = std::clamp( (int)std::floor( low / a.binHz ), 1, count - 1 );
			int last          = std::clamp( (int)std::ceil( high / a.binHz ), first, count - 1 );
			float db          = -140.0f;
			for( int b = first; b <= last; ++b )
				db = std::max( db, a.spectrumDb[ b ] );
			p.spectrum[ i ] = (uint8_t)std::clamp( ( db + 140.0f ) * 1.8f, 0.0f, 255.0f );
		}
		found.push_back( p );

		const FrameEvents& e = a.events;
		if( e.band[ BAND_KICK ] )
			marks.push_back( { time, MARKER_KICK, e.kickForce, e.kickMuffled } );
		if( e.band[ BAND_HATS ] )
			marks.push_back( { time, MARKER_HAT } );
		if( e.beat )
			marks.push_back( { time, e.bar ? MARKER_BAR : MARKER_BEAT } );
	};

	const bool isWave = fs::u8path( file ).extension() == ".wav";
	std::string failure;
	if( isWave )
	{
		std::vector< float > wav;
		if( !ReadWav( file, wav, rate ) || rate <= 0 )
			failure = "WAV illisible";
		else
		{
			mono16.resize( wav.size() );
			for( size_t i = 0; i < wav.size(); ++i )
				mono16[ i ] = (int16_t)std::clamp( std::lround( wav[ i ] * 32767.0f ), -32768L, 32767L );
			SpectrumBuilder builder;
			std::vector< SpectrumFrame > frames;
			for( size_t at = 0; at < wav.size() && !cancel; at += SpectrumBuilder::HOP )
			{
				const int count   = (int)std::min< size_t >( SpectrumBuilder::HOP, wav.size() - at );
				const double time = ( at + count - 1 ) / (double)rate;
				frames.clear();
				builder.Push( wav.data() + at, count, time, rate, frames );
				engine.Process( time, frames, rate, macros );
				keep( time );
				progress = (float)( at + count ) / wav.size();
			}
		}
	}
	else
	{
		RecordingReader reader;
		if( !reader.Open( file ) )
			failure = "enregistrement illisible";
		else
		{
			const long long size = (long long)fs::file_size( fs::u8path( file ) );
			const long long each = 8 + 2LL * reader.bins;
			double time;
			std::vector< float > mags;
			long long done = 0;
			while( !cancel && reader.Next( time, mags ) )
			{
				std::vector< SpectrumFrame > frames{ { time, mags } };
				engine.Process( time, frames, reader.sampleRate, macros );
				keep( time );
				progress = (float)( 12 + ( ++done ) * each ) / size;
			}
		}
	}

	std::vector< HistoryFrame > view;// the whole recording, for the overview
	view.reserve( found.size() );
	for( const ReplayPoint& p : found )
	{
		HistoryFrame f = {};
		f.time         = p.time;
		for( int b = 0; b < BAND_COUNT; ++b )
			f.band[ b ] = p.bandNorm[ b ];
		std::memcpy( f.output, p.outputs, sizeof( f.output ) );
		f.scene = p.scene;
		view.push_back( f );
	}

	std::lock_guard< std::mutex > lock( mutex );
	if( cancel )
		return;
	error      = failure;
	points     = std::move( found );
	markers    = std::move( marks );
	overview   = std::move( view );
	spectrumHz = std::move( hz );
	sound      = std::move( mono16 );
	soundRate  = rate;
	ready      = failure.empty() && !points.empty();
	busy       = false;
}

bool ReplaySession::Ready() const
{
	std::lock_guard< std::mutex > lock( mutex );
	return ready;
}

std::string ReplaySession::Error() const
{
	std::lock_guard< std::mutex > lock( mutex );
	return error;
}

std::string ReplaySession::Path() const
{
	std::lock_guard< std::mutex > lock( mutex );
	return path;
}

bool ReplaySession::HasSound() const
{
	std::lock_guard< std::mutex > lock( mutex );
	return !sound.empty();
}

double ReplaySession::Duration() const
{
	std::lock_guard< std::mutex > lock( mutex );
	return points.empty() ? 0.0 : points.back().time;
}

double ReplaySession::Position()
{
	if( !playing )
		return pausedAt;
	const double position = playFrom + ( Now() - playClock ) * speed;
	if( position >= Duration() )
	{
		Pause();
		pausedAt = Duration();
	}
	return std::min( position, Duration() );
}

void ReplaySession::Play()
{
	if( !Ready() || playing )
		return;
	if( pausedAt >= Duration() )
		pausedAt = 0.0;
	playFrom  = pausedAt;
	playClock = Now();
	playing   = true;
	StartSound();
}

void ReplaySession::Pause()
{
	if( !playing )
		return;
	pausedAt = std::min( playFrom + ( Now() - playClock ) * speed, Duration() );
	playing  = false;
	StopSound();
}

void ReplaySession::Seek( double seconds )
{
	const bool wasPlaying = playing;
	Pause();
	pausedAt = std::clamp( seconds, 0.0, Duration() );
	if( wasPlaying )
		Play();
}

void ReplaySession::SetSpeed( float newSpeed )
{
	const bool wasPlaying = playing;
	Pause();
	speed = newSpeed;
	if( wasPlaying )
		Play();
}

// The sound is only heard at normal speed: a WAV image from the play position, given to the
// system player.
void ReplaySession::StartSound()
{
#ifdef _WIN32
	std::lock_guard< std::mutex > lock( mutex );
	if( sound.empty() || speed != 1.0f )
		return;
	const size_t first  = std::min( sound.size(), (size_t)( playFrom * soundRate ) );
	const uint32_t size = (uint32_t)( ( sound.size() - first ) * 2 );
	soundBuffer.assign( 44 + size, 0 );
	unsigned char* h = soundBuffer.data();
	auto u32         = [ & ]( int at, uint32_t v ) {
        for( int i = 0; i < 4; ++i )
            h[ at + i ] = (unsigned char)( v >> ( 8 * i ) );
	};
	std::memcpy( h, "RIFF", 4 );
	u32( 4, 36 + size );
	std::memcpy( h + 8, "WAVEfmt ", 8 );
	u32( 16, 16 );
	h[ 20 ] = 1;// PCM
	h[ 22 ] = 1;// mono
	u32( 24, (uint32_t)soundRate );
	u32( 28, (uint32_t)soundRate * 2 );
	h[ 32 ] = 2;
	h[ 34 ] = 16;
	std::memcpy( h + 36, "data", 4 );
	u32( 40, size );
	std::memcpy( h + 44, sound.data() + first, size );
	PlaySoundW( (LPCWSTR)soundBuffer.data(), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT );
#endif
}

void ReplaySession::StopSound()
{
#ifdef _WIN32
	PlaySoundW( nullptr, nullptr, 0 );
#endif
}

Snapshot ReplaySession::At( double seconds, const Snapshot& base ) const
{
	std::lock_guard< std::mutex > lock( mutex );
	Snapshot s = base;
	if( !ready )
		return s;
	auto after = std::upper_bound( points.begin(), points.end(), seconds,
	                               []( double t, const ReplayPoint& p ) { return t < p.time; } );
	const ReplayPoint& p = after == points.begin() ? points.front() : *( after - 1 );

	s.time         = p.time;
	s.bpm          = p.bpm;
	s.confidence   = p.confidence;
	s.locked       = p.locked;
	s.hasTempo     = p.hasTempo;
	s.beatPosition = p.beatPosition;
	s.scene        = (Scene)p.scene;
	s.sceneStart   = p.sceneStart;
	s.kickForce    = p.kickForce;
	s.kickMuffled  = p.kickMuffled;
	for( int b = 0; b < BAND_COUNT; ++b )
	{
		s.bandDb[ b ]   = p.bandDb[ b ];
		s.bandNorm[ b ] = p.bandNorm[ b ];
	}
	s.outputs.assign( p.outputs, p.outputs + std::min< size_t >( base.outputs.size(), MAX_PLOTTED_OUTPUTS ) );
	s.spectrumHz = spectrumHz;
	s.spectrumDb.resize( REPLAY_SPECTRUM_BINS );
	for( int i = 0; i < REPLAY_SPECTRUM_BINS; ++i )
		s.spectrumDb[ i ] = p.spectrum[ i ] / 1.8f - 140.0f;

	const double from = p.time - HISTORY_SECONDS;
	auto first        = std::lower_bound( overview.begin(), overview.end(), from,
	                                      []( const HistoryFrame& f, double t ) { return f.time < t; } );
	auto last         = std::upper_bound( overview.begin(), overview.end(), p.time,
	                                      []( double t, const HistoryFrame& f ) { return t < f.time; } );
	s.history.assign( first, last );
	s.markers.clear();
	for( const Marker& m : markers )
		if( m.time >= from && m.time <= p.time )
			s.markers.push_back( m );

	s.audio                  = true;
	s.diagnostics.rendered   = true;
	s.diagnostics.audioRate  = 93.0f;
	s.diagnostics.fftMax     = 1.0f;
	s.diagnostics.status     = "replay : " + fs::u8path( path ).filename().u8string();
	s.recording              = false;
	return s;
}

}//End namespace audiolink
