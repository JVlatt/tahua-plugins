// AudioLinkCalibrate <calibration dir> <stems dir>
// Scores the live analysis against reference events built offline, without hand annotations.
//   <calibration dir>/<category>/<set>.wav   whole DJ sets, one folder per category
//   <stems dir>/<set>/drums.wav               the set's drums alone (Demucs --two-stems=drums)
// On the drums alone the kicks are clean, and the whole set is known in advance: the reference
// kicks, tempo, breaks, breakdowns and drops are read from it looking both ways. The full mix
// then goes through the live analysis, frame by frame like in the plugin, and is compared.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "Analyzer.h"
#include "Recording.h"
#include "Spectrum.h"

using namespace audiolink;
namespace fs = std::filesystem;

// What the bench scores: the kick going missing (a break, then a breakdown once long) and
// the drop (the intense tier entered at once).
enum class Kind
{
	Break,
	Breakdown,
	Drop
};
static const char* KindName( Kind k )
{
	return k == Kind::Break ? "Break" : k == Kind::Breakdown ? "Breakdown" : "Drop";
}

struct Event
{
	double time;
	Kind kind;
};

struct Reference
{
	std::vector< double > kicks;
	std::vector< double > allKicks;                   // every kick hit, rolls included
	std::vector< std::pair< double, double > > period;// kick time, local beat period
	std::vector< Event > events;                      // Break, Breakdown, Drop (candidates), for reference.csv
	struct Gap
	{
		double start, end;// last kick before, first kick after
		double missed;    // beats without kick
	};
	std::vector< Gap > gaps;
};

// A breakdown is a gap of at least 4 bars: the user calls 2-bar cuts (even 8 s) "breaks".
static constexpr double BREAKDOWN_MISSED = 16.0;

struct Live
{
	std::vector< double > kicks;
	std::vector< Event > events;
	std::vector< std::pair< double, float > > bpm;// once a second, while locked
	std::vector< bool > silent;                   // once a second: in a break or a breakdown
	std::vector< std::pair< double, float > > hits;// every low-end hit (frame time) and its force
	int sceneChanges = 0;                         // entered or resumed
	double seconds = 0.0;
};

static float Body( const KickHit& h )
{
	return 10.0f * std::log10( std::pow( 10.0f, h.sub / 10.0f ) + std::pow( 10.0f, h.punch / 10.0f ) );
}

static double Median( std::vector< double > v )
{
	if( v.empty() )
		return 0.0;
	std::nth_element( v.begin(), v.begin() + v.size() / 2, v.end() );
	return v[ v.size() / 2 ];
}

// Reference events from the drums alone, looking at what comes before and after.
static Reference BuildReference( const std::vector< float >& drums, int rate )
{
	KickDetector detector;// the reference keeps the original threshold: the drums alone have no bass to hide the kick
	detector.onsetRatio = 1.6f;
	detector.rearmRatio = 1.2f;
	std::vector< KickHit > hits;
	const int block = 4096;
	for( size_t at = 0; at < drums.size(); at += block )
	{
		const int count = (int)std::min< size_t >( block, drums.size() - at );
		detector.Push( drums.data() + at, count, ( at + count - 1 ) / (double)rate, rate, hits );
	}

	Reference ref;
	// Kicks: the low-end hits within 10 dB of the strongest ones around (+-10 s), one per 0.25 s.
	std::vector< float > body( hits.size() );
	for( size_t i = 0; i < hits.size(); ++i )
		body[ i ] = Body( hits[ i ] );
	std::vector< size_t > kept;
	size_t lo = 0, hi = 0;
	for( size_t i = 0; i < hits.size(); ++i )
	{
		while( hits[ lo ].time < hits[ i ].time - 10.0 )
			++lo;
		while( hi < hits.size() && hits[ hi ].time < hits[ i ].time + 10.0 )
			++hi;
		const float localMax = *std::max_element( body.begin() + lo, body.begin() + hi );
		if( body[ i ] < localMax - 10.0f || body[ i ] < -50.0f )
			continue;
		// Every kick hit, rolls included (16ths at 180 BPM are 83 ms apart).
		if( ref.allKicks.empty() || hits[ i ].time - ref.allKicks.back() >= 0.075 )
			ref.allKicks.push_back( hits[ i ].time );
		if( !kept.empty() && hits[ i ].time - hits[ kept.back() ].time < 0.25 )
		{
			if( body[ i ] > body[ kept.back() ] )
				kept.back() = i;
			continue;
		}
		kept.push_back( i );
	}
	std::vector< float > kickBody;
	for( size_t i : kept )
	{
		ref.kicks.push_back( hits[ i ].time );
		kickBody.push_back( body[ i ] );
	}

	// Beat period around each kick: median of the kick intervals over +-8 s.
	const size_t n = ref.kicks.size();
	std::vector< double > period( n, 60.0 / 145.0 );
	for( size_t i = 0; i < n; ++i )
	{
		std::vector< double > intervals;
		for( size_t j = i; j > 0 && ref.kicks[ i ] - ref.kicks[ j ] < 8.0; --j )
			intervals.push_back( ref.kicks[ j ] - ref.kicks[ j - 1 ] );
		for( size_t j = i + 1; j < n && ref.kicks[ j ] - ref.kicks[ i ] < 8.0; ++j )
			intervals.push_back( ref.kicks[ j ] - ref.kicks[ j - 1 ] );
		intervals.erase( std::remove_if( intervals.begin(), intervals.end(), []( double d ) { return d < 60.0 / 235.0 || d > 60.0 / 115.0; } ),
		                 intervals.end() );
		if( intervals.size() >= 4 )
			period[ i ] = Median( intervals );
		else if( i > 0 )
			period[ i ] = period[ i - 1 ];
		ref.period.push_back( { ref.kicks[ i ], period[ i ] } );
	}

	// Full groove level around a kick: the 90th percentile of the kick bodies over +-60 s.
	auto fullLevel = [ & ]( size_t i ) {
		std::vector< float > v;
		for( size_t j = 0; j < n; ++j )
			if( std::abs( ref.kicks[ j ] - ref.kicks[ i ] ) < 60.0 )
				v.push_back( kickBody[ j ] );
		std::sort( v.begin(), v.end() );
		return v[ (size_t)( v.size() * 0.9 ) ];
	};
	auto meanBody = [ & ]( size_t from, size_t to ) {// kicks [from, to)
		double sum = 0.0;
		for( size_t j = from; j < to; ++j )
			sum += kickBody[ j ];
		return to > from ? (float)( sum / ( to - from ) ) : -140.0f;
	};

	// Gaps in the kick: a break, a breakdown from 8 missing beats, and a drop when the kick
	// comes back at full level after a breakdown, or after a build-up with softer kicks.
	for( size_t i = 0; i + 1 < n; ++i )
	{
		const double p      = period[ i ];
		const double gap    = ref.kicks[ i + 1 ] - ref.kicks[ i ];
		const double missed = gap / p - 1.0;
		if( missed < 1.5 )
			continue;
		ref.gaps.push_back( { ref.kicks[ i ], ref.kicks[ i + 1 ], missed } );
		ref.events.push_back( { ref.kicks[ i ], missed >= BREAKDOWN_MISSED ? Kind::Breakdown : Kind::Break } );
		if( missed < 3.0 || i + 9 > n || i < 8 )
			continue;
		const float full   = fullLevel( i + 1 );
		const float after  = meanBody( i + 1, i + 9 );
		const float before = meanBody( i - 7, i + 1 );
		if( after >= full - 2.0f && ( missed >= 16.0 || before <= after - 1.5f ) )
			ref.events.push_back( { ref.kicks[ i + 1 ], Kind::Drop } );
	}
	return ref;
}

// The full mix through the analysis, one hop at a time, like the plugin.
// Everything the bench varies: the plugin settings, the analyser thresholds and the kick detector.
struct Params
{
	Config config;
	Tuning tuning;
	float onsetRatio = 1.25f;
};

// The mix is kept in 16 bits (half the memory): a whole set is about 0.6 GB an hour.
static Live RunLive( const std::vector< int16_t >& mix, int rate, const Params& params )
{
	Live live;
	Analyzer analyzer;
	analyzer.tuning = params.tuning;
	SpectrumBuilder builder;
	builder.kickDetector.onsetRatio = params.onsetRatio;
	builder.kickDetector.rearmRatio = 1.0f + ( params.onsetRatio - 1.0f ) / 3.0f;
	const Config& config            = params.config;
	Macros macros;
	std::vector< SpectrumFrame > frames;
	double nextSecond = 1.0;
	float block[ SpectrumBuilder::HOP ];
	Scene lastScene    = analyzer.scene;
	bool wasMissing    = false;
	bool breakdownSent = false;
	for( size_t at = 0; at < mix.size(); at += SpectrumBuilder::HOP )
	{
		const int count   = (int)std::min< size_t >( SpectrumBuilder::HOP, mix.size() - at );
		const double time = ( at + count - 1 ) / (double)rate;
		frames.clear();
		for( int i = 0; i < count; ++i )
			block[ i ] = mix[ at + i ] / 32768.0f;
		builder.Push( block, count, time, rate, frames );
		for( const SpectrumFrame& f : frames )
		{
			analyzer.Process( f.time, f.magnitudes.data(), (int)f.magnitudes.size(), (float)rate, config, macros,
			                  f.hasKicks ? &f.kicks : nullptr );
			if( analyzer.events.band[ BAND_KICK ] )
				live.kicks.push_back( analyzer.lastKick );
			if( analyzer.events.hitForce >= 0.0f )
				live.hits.push_back( { f.time, analyzer.events.hitForce } );
			// The kick going missing (a break), still missing after breakdownBeats (a breakdown),
			// and the drop: the intense tier entered with a resync.
			if( analyzer.kickMissing && !wasMissing )
			{
				live.events.push_back( { f.time, Kind::Break } );
				breakdownSent = false;
			}
			if( analyzer.kickMissing && !breakdownSent && ( f.time - analyzer.kickMissingSince ) / analyzer.period >= config.breakdownBeats )
			{
				live.events.push_back( { f.time, Kind::Breakdown } );
				breakdownSent = true;
			}
			wasMissing = analyzer.kickMissing;
			if( analyzer.events.resync )// the drop restarts the bar (no tap or forced drop here)
				live.events.push_back( { f.time, Kind::Drop } );
			if( analyzer.scene != lastScene )
			{
				lastScene = analyzer.scene;
				++live.sceneChanges;
			}
			if( f.time >= nextSecond )
			{
				if( analyzer.locked )
					live.bpm.push_back( { f.time, analyzer.bpm } );
				live.silent.push_back( analyzer.kickMissing );
				nextSecond += 1.0;
			}
		}
	}
	live.seconds = mix.size() / (double)rate;
	return live;
}

// reference / found: how many; matched: references found; right: found that are right.
struct Count
{
	int reference = 0, found = 0, matched = 0, right = 0;
	double delay = 0.0;// summed delay of the matched references (scenes)
	void Add( const Count& c )
	{
		reference += c.reference;
		found += c.found;
		matched += c.matched;
		right += c.right;
		delay += c.delay;
	}
	double Precision() const { return found ? right / (double)found : 0.0; }
	double Recall() const { return reference ? matched / (double)reference : 0.0; }
	double F1() const
	{
		const double p = Precision(), r = Recall();
		return p + r > 0.0 ? 2.0 * p * r / ( p + r ) : 0.0;
	}
};

// Each reference time matched to at most one found time within the tolerance.
static Count Match( const std::vector< double >& reference, const std::vector< double >& found, double tolerance )
{
	Count c{ (int)reference.size(), (int)found.size(), 0, 0 };
	std::vector< bool > used( found.size(), false );
	size_t start = 0;
	for( double t : reference )
	{
		while( start < found.size() && found[ start ] < t - tolerance )
			++start;
		for( size_t j = start; j < found.size() && found[ j ] <= t + tolerance; ++j )
			if( !used[ j ] )
			{
				used[ j ] = true;
				++c.matched;
				break;
			}
	}
	c.right = c.matched;
	return c;
}

static std::vector< double > Times( const std::vector< Event >& events, Kind kind )
{
	std::vector< double > t;
	for( const Event& e : events )
		if( e.kind == kind )
			t.push_back( e.time );
	return t;
}

// Scene entries against the kick gaps: an entry of `kind` is right inside a gap of `rightIn`
// beats or more; a gap of `wanted` beats (and less than `wantedMax`) is found when an entry of
// `kind` falls inside it.
static Count MatchGaps( const Reference& ref, const std::vector< double >& entries, double rightIn, double wanted, double wantedMax )
{
	Count c;
	c.found = (int)entries.size();
	auto inside = []( const Reference::Gap& g, double t ) { return t >= g.start && t <= g.end + 0.1; };
	for( double t : entries )
		for( const Reference::Gap& g : ref.gaps )
			if( g.missed >= rightIn && inside( g, t ) )
			{
				++c.right;
				break;
			}
	for( const Reference::Gap& g : ref.gaps )
		if( g.missed >= wanted && g.missed < wantedMax )
		{
			++c.reference;
			for( double t : entries )
				if( inside( g, t ) )
				{
					++c.matched;
					c.delay += t - g.start;
					break;
				}
		}
	return c;
}

// Force thresholds tried for the "all kicks" source.
static constexpr float ANY_THRESHOLDS[] = { 0.7f, 0.8f, 0.85f, 0.9f, 0.95f, 0.99f };
static constexpr int ANY_THRESHOLD_COUNT = 6;

struct Result
{
	Count kicks, breaks, breakdowns, drops;
	Count allKicks[ ANY_THRESHOLD_COUNT ];// "all kicks" source, per force threshold
	int bpmGood = 0, bpmSeconds = 0;
	int phaseGood[ 2 ] = {}, phaseSeconds[ 2 ] = {};// [0] kick heard, [1] kick missing
	int sceneChanges = 0, referenceChanges = 0;
	double Phases() const
	{
		double sum = 0.0;
		for( int k = 0; k < 2; ++k )
			sum += phaseSeconds[ k ] ? phaseGood[ k ] / (double)phaseSeconds[ k ] : 0.0;
		return sum / 2.0;
	}
	// 1 when the scenes change no more often than the kick comes and goes.
	double Stability() const { return sceneChanges ? std::min( 1.0, referenceChanges / (double)sceneChanges ) : 1.0; }
	double seconds = 0.0;
	void Add( const Result& r )
	{
		for( int k = 0; k < 2; ++k )
		{
			phaseGood[ k ] += r.phaseGood[ k ];
			phaseSeconds[ k ] += r.phaseSeconds[ k ];
		}
		referenceChanges += r.referenceChanges;
		sceneChanges += r.sceneChanges;
		kicks.Add( r.kicks );
		for( int k = 0; k < ANY_THRESHOLD_COUNT; ++k )
			allKicks[ k ].Add( r.allKicks[ k ] );
		breaks.Add( r.breaks );
		breakdowns.Add( r.breakdowns );
		drops.Add( r.drops );
		bpmGood += r.bpmGood;
		bpmSeconds += r.bpmSeconds;
		seconds += r.seconds;
	}
};

static Result Score( const Reference& ref, const Live& live )
{
	Result r;
	r.seconds = live.seconds;
	r.kicks   = Match( ref.kicks, live.kicks, 0.05 );
	for( int k = 0; k < ANY_THRESHOLD_COUNT; ++k )
	{
		std::vector< double > found;
		for( const auto& [ t, force ] : live.hits )
			if( force >= ANY_THRESHOLDS[ k ] )
				found.push_back( t - 0.025 );// the frame comes about 25 ms after the attack
		r.allKicks[ k ] = Match( ref.allKicks, found, 0.04 );
	}
	// A break is right in any gap (it also starts a breakdown); a breakdown only in a long one.
	r.breaks     = MatchGaps( ref, Times( live.events, Kind::Break ), 1.5, 1.5, BREAKDOWN_MISSED );
	r.breakdowns = MatchGaps( ref, Times( live.events, Kind::Breakdown ), BREAKDOWN_MISSED, BREAKDOWN_MISSED, 1e9 );
	// Drops: the reference is only a candidate list (see BuildReference), shown, not scored.
	r.drops = Match( Times( ref.events, Kind::Drop ), Times( live.events, Kind::Drop ), 2.0 );
	// Tempo: share of the seconds with a locked BPM within 1 % of the reference.
	for( const auto& [ time, bpm ] : live.bpm )
	{
		auto it = std::lower_bound( ref.period.begin(), ref.period.end(), std::make_pair( time, 0.0 ) );
		if( it == ref.period.end() || std::abs( it->first - time ) > 4.0 )
			continue;// no kick around: no reference tempo
		const double truth = 60.0 / it->second;
		r.bpmGood += std::abs( bpm - truth ) / truth < 0.01 ? 1 : 0;
	}
	for( double t = 0.0; t < live.seconds; t += 1.0 )// seconds with a kick around: a tempo can be known
	{
		auto it = std::lower_bound( ref.period.begin(), ref.period.end(), std::make_pair( t, 0.0 ) );
		r.bpmSeconds += it != ref.period.end() && std::abs( it->first - t ) <= 4.0 ? 1 : 0;
	}
	// Phases, second by second: break or breakdown exactly while the kick is missing. The
	// second after each edge is not counted: the live analysis needs a moment to hear it.
	r.sceneChanges     = live.sceneChanges;
	r.referenceChanges = 2 * (int)ref.gaps.size();
	if( ref.kicks.empty() )
		return r;
	size_t g = 0;
	for( size_t i = 0; i < live.silent.size(); ++i )
	{
		const double t = i + 1.0;
		if( t < ref.kicks.front() || t > ref.kicks.back() )
			continue;
		while( g < ref.gaps.size() && ref.gaps[ g ].end + 1.0 < t )
			++g;
		bool silent = false, edge = false;
		if( g < ref.gaps.size() && t > ref.gaps[ g ].start - 1.0 )
		{
			const Reference::Gap& gap = ref.gaps[ g ];
			const double from         = gap.start + ( gap.end - gap.start ) / ( gap.missed + 1.0 ) * 2.0;// 2 beats in
			silent                    = t > from && t < gap.end;
			edge                      = ( t > gap.start && t < from + 1.0 ) || std::abs( t - gap.end ) < 1.0;
		}
		if( edge )
			continue;
		++r.phaseSeconds[ silent ];
		r.phaseGood[ silent ] += live.silent[ i ] == silent ? 1 : 0;
	}
	return r;
}

static void Print( const char* name, const Result& r )
{
	const double hours = r.seconds / 3600.0;
	auto line          = []( const char* label, const Count& c ) {
        std::printf( "   %-10s F1 %5.1f%%   trouvés %4.1f%% (%d/%d)   justes %5.1f%% (%d/%d)", label, 100.0 * c.F1(), 100.0 * c.Recall(),
                     c.matched, c.reference, 100.0 * c.Precision(), c.right, c.found );
	};
	std::printf( "%-44s %4.0f min\n", name, r.seconds / 60.0 );
	line( "kicks", r.kicks );
	std::printf( "\n   tous les kicks (rolls compris), F1 selon le seuil de force :" );
	for( int k = 0; k < ANY_THRESHOLD_COUNT; ++k )
		std::printf( "  %.2f: %.1f%%", ANY_THRESHOLDS[ k ], 100.0 * r.allKicks[ k ].F1() );
	std::printf( "\n   BPM juste  %5.1f%% du temps avec kick\n", r.bpmSeconds ? 100.0 * r.bpmGood / r.bpmSeconds : 0.0 );
	line( "breaks", r.breaks );
	std::printf( "   retard %.1f s\n", r.breaks.matched ? r.breaks.delay / r.breaks.matched : 0.0 );
	line( "breakdowns", r.breakdowns );
	std::printf( "   retard %.1f s\n", r.breakdowns.matched ? r.breakdowns.delay / r.breakdowns.matched : 0.0 );
	std::printf( "   phases     %5.1f%% justes (avec kick %.1f%%, sans kick %.1f%%)\n", 100.0 * r.Phases(),
	             r.phaseSeconds[ 0 ] ? 100.0 * r.phaseGood[ 0 ] / r.phaseSeconds[ 0 ] : 0.0,
	             r.phaseSeconds[ 1 ] ? 100.0 * r.phaseGood[ 1 ] / r.phaseSeconds[ 1 ] : 0.0 );
	std::printf( "   stabilité  %5.1f%%   %.0f changements de scène / h (le kick va et vient %.0f fois / h)\n", 100.0 * r.Stability(),
	             hours > 0 ? r.sceneChanges / hours : 0.0, hours > 0 ? r.referenceChanges / hours : 0.0 );
	std::printf( "   drops      %d détectés (%.1f / h), %d candidats de référence, %d en commun (non noté)\n", r.drops.found,
	             hours > 0 ? r.drops.found / hours : 0.0, r.drops.reference, r.drops.matched );
}

static void WriteEvents( const fs::path& path, const Reference& ref )
{
	std::ofstream file( path );
	file << std::fixed << std::setprecision( 3 );
	for( const Event& e : ref.events )
		file << e.time << ';' << KindName( e.kind ) << '\n';
}

// The bench's score: kicks, tempo, breaks and breakdowns weigh the same.
static double Objective( const Result& r )
{
	const double bpm = r.bpmSeconds ? r.bpmGood / (double)r.bpmSeconds : 0.0;
	const double phases = r.Phases();
	return ( r.kicks.F1() + bpm + r.breaks.F1() + r.breakdowns.F1() + phases + r.Stability() ) / 6.0;
}

struct Set
{
	std::string category, name;
	fs::path mix, drums;
	Reference ref;
	std::vector< int16_t > audio;// the full mix
	double bpm = 0.0;           // median tempo of the reference
	int rate = 0;
};

// Runs every candidate on every set, all at once on the CPU's cores.
static std::vector< std::vector< Result > > Evaluate( const std::vector< Set >& sets, const std::vector< Params >& candidates )
{
	std::vector< std::vector< Result > > results( candidates.size(), std::vector< Result >( sets.size() ) );
	std::atomic< size_t > next{ 0 };
	const size_t tasks = candidates.size() * sets.size();
	std::vector< std::thread > threads;
	const unsigned count = std::max( 1u, std::thread::hardware_concurrency() );
	for( unsigned t = 0; t < count; ++t )
		threads.emplace_back( [ & ]() {
			for( size_t task; ( task = next++ ) < tasks; )
			{
				const size_t c = task / sets.size(), s = task % sets.size();
				// Fast styles (psycore, hi-tech): the VJ sets the BPM range of the preset to them.
				Params p = candidates[ c ];
				if( sets[ s ].bpm > 175.0 )
				{
					p.config.minBpm = 150.0f;
					p.config.maxBpm = 230.0f;
				}
				results[ c ][ s ] = Score( sets[ s ].ref, RunLive( sets[ s ].audio, sets[ s ].rate, p ) );
			}
		} );
	for( std::thread& t : threads )
		t.join();
	return results;
}

static Result Total( const std::vector< Result >& perSet )
{
	Result all;
	for( const Result& r : perSet )
		all.Add( r );
	return all;
}

static void Report( const std::vector< Set >& sets, const std::vector< Result >& perSet )
{
	std::map< std::string, Result > byCategory;
	for( size_t s = 0; s < sets.size(); ++s )
	{
		Print( sets[ s ].name.c_str(), perSet[ s ] );
		byCategory[ sets[ s ].category ].Add( perSet[ s ] );
	}
	std::printf( "\n" );
	for( const auto& [ category, r ] : byCategory )
		Print( ( "[" + category + "]" ).c_str(), r );
	const Result all = Total( perSet );
	Print( "[TOTAL]", all );
	std::printf( "score %.3f\n", Objective( all ) );
}

// One setting the sweep varies, and the values it tries.
struct Knob
{
	const char* name;
	std::function< float&( Params& ) > get;
	std::vector< float > values;
};

static void PrintParams( const std::vector< Knob >& knobs, Params p )
{
	for( const Knob& k : knobs )
		std::printf( "   %-20s %g\n", k.name, k.get( p ) );
}

int main( int argc, char** argv )
{
	if( argc < 3 )
	{
		std::printf( "usage: AudioLinkCalibrate <calibration dir> <stems dir> [--sweep]\n" );
		return 1;
	}
	const fs::path root = fs::u8path( argv[ 1 ] ), stems = fs::u8path( argv[ 2 ] );
	const bool sweep    = argc > 3 && std::string( argv[ 3 ] ) == "--sweep";
	const bool compare  = argc > 3 && std::string( argv[ 3 ] ) == "--compare";
	// AL_ONLY=Groovy,Forest: only these categories (all the mixes are held in memory).
	const std::string only = getenv( "AL_ONLY" ) ? "," + std::string( getenv( "AL_ONLY" ) ) + "," : "";
	std::vector< Set > sets;
	for( const auto& dir : fs::directory_iterator( root ) )
		if( dir.is_directory() &&
		    ( only.empty() || only.find( "," + dir.path().filename().u8string() + "," ) != std::string::npos ) )
			for( const auto& file : fs::directory_iterator( dir.path() ) )
				if( file.path().extension() == L".wav" || file.path().extension() == L".WAV" )
				{
					Set s;
					s.category = dir.path().filename().u8string();
					s.name     = file.path().stem().u8string();
					s.mix      = file.path();
					s.drums    = stems / file.path().stem() / L"drums.wav";
					if( fs::exists( s.drums ) )
						sets.push_back( std::move( s ) );
					else
						std::printf( "pas de batterie séparée pour %s, ignoré\n", s.name.c_str() );
				}

	// References from the drums, then the mixes, kept in memory for the sweep.
	// Four at a time: reading a WAV briefly takes about three times its size.
	std::vector< std::thread > threads;
	std::atomic< bool > failed{ false };
	std::atomic< size_t > nextSet{ 0 };
	for( int t = 0; t < 4; ++t )
		threads.emplace_back( [ & ]() {
			for( size_t i; ( i = nextSet++ ) < sets.size(); )
			{
				Set& s = sets[ i ];
				std::vector< float > audio;
				int rate = 0;
				if( !ReadWav( s.drums.u8string(), audio, rate ) )
				{
					failed = true;
					return;
				}
				s.ref = BuildReference( audio, rate );
				std::vector< double > periods;
				for( const auto& kp : s.ref.period )
					periods.push_back( kp.second );
				s.bpm = periods.empty() ? 0.0 : 60.0 / Median( periods );
				WriteEvents( s.drums.parent_path() / L"reference.csv", s.ref );
				if( !ReadWav( s.mix.u8string(), audio, s.rate ) )
				{
					failed = true;
					return;
				}
				s.audio.resize( audio.size() );
				for( size_t j = 0; j < audio.size(); ++j )
					s.audio[ j ] = (int16_t)std::lround( std::clamp( audio[ j ], -1.0f, 1.0f ) * 32767.0f );
			}
		} );
	for( std::thread& t : threads )
		t.join();
	if( failed )
	{
		std::printf( "lecture impossible d'un des fichiers\n" );
		return 1;
	}

	std::vector< Knob > knobs = {
		{ "onsetRatio", []( Params& p ) -> float& { return p.onsetRatio; }, { 1.15f, 1.25f, 1.35f, 1.45f, 1.6f } },
		{ "kickStrengthShare", []( Params& p ) -> float& { return p.tuning.kickStrengthShare; }, { 0.2f, 0.3f, 0.4f, 0.5f, 0.6f } },
		{ "returnStrengthShare", []( Params& p ) -> float& { return p.tuning.returnStrengthShare; }, { 0.3f, 0.4f, 0.5f, 0.6f, 0.8f } },
		{ "minKickForce", []( Params& p ) -> float& { return p.tuning.minKickForce; }, { 0.0f, 0.1f, 0.2f, 0.3f, 0.5f } },
		{ "minGridShare", []( Params& p ) -> float& { return p.tuning.minGridShare; }, { 0.1f, 0.15f, 0.2f, 0.3f } },
		{ "tempoChangeShare", []( Params& p ) -> float& { return p.tuning.tempoChangeShare; }, { 0.25f, 0.35f, 0.45f } },
		{ "breakBeats", []( Params& p ) -> float& { return p.tuning.breakBeats; }, { 1.5f, 2.0f, 2.5f, 3.0f } },
		{ "breakKickDb", []( Params& p ) -> float& { return p.tuning.breakKickDb; }, { 4.0f, 6.0f, 8.0f, 10.0f, 14.0f } },
		{ "breakdownBeats", []( Params& p ) -> float& { return p.config.breakdownBeats; }, { 8.0f, 12.0f, 16.0f } },
	};
	const Params defaults;
	if( compare )// the settings of each calibration so far, side by side
	{
		Params original;// before any calibration
		original.onsetRatio                = 1.6f;
		original.tuning.kickStrengthShare   = 0.4f;
		original.tuning.returnStrengthShare = 0.0f;// a break ended on any accepted kick
		original.tuning.minGridShare        = 0.2f;
		original.tuning.breakKickDb         = 10.0f;
		original.tuning.minKickForce        = 0.0f;
		original.tuning.breakBeats          = 1.5f;
		original.tuning.tempoChangeShare    = 0.35f;
		original.config.breakdownBeats      = 8.0f;
		const char* const names[] = { "d'origine", "actuels" };
		const auto results        = Evaluate( sets, { original, defaults } );
		for( size_t c = 0; c < results.size(); ++c )
		{
			std::printf( "\n=== Réglages %s\n", names[ c ] );
			Report( sets, results[ c ] );
		}
		return 0;
	}
	if( argc > 3 && std::string( argv[ 3 ] ) == "--cut" )// the calm at once on a cut kick: its two thresholds
	{
		std::vector< Params > grid;
		for( float late : { 1.5f, 2.0f, 2.5f, 100.0f } )// 100: off
			for( float quiet : { 3.0f, 6.0f, 9.0f } )
			{
				Params p             = defaults;
				p.tuning.lateBeats   = late;
				p.tuning.quietDb     = quiet;
				grid.push_back( p );
			}
		const auto results = Evaluate( sets, grid );
		for( size_t c = 0; c < grid.size(); ++c )
		{
			const Result t = Total( results[ c ] );
			std::printf( "late %5.1f quiet %4.1f   breaks F1 %.3f  breakdowns F1 %.3f  phases %.3f  stability %.3f  score %.3f\n",
			             grid[ c ].tuning.lateBeats, grid[ c ].tuning.quietDb, t.breaks.F1(), t.breakdowns.F1(), t.Phases(),
			             t.Stability(), Objective( t ) );
		}
		return 0;
	}
	std::vector< Result > base = Evaluate( sets, { defaults } )[ 0 ];
	std::printf( "\n=== Réglages actuels\n" );
	Report( sets, base );
	if( !sweep )
		return 0;

	// Coordinate descent: each round tries every value of every knob around the current best,
	// then keeps the best single change (or all the best values together, if that is better).
	Params best      = defaults;
	double bestScore = Objective( Total( base ) );
	for( int round = 1; round <= 3; ++round )
	{
		std::vector< Params > candidates;
		std::vector< std::pair< size_t, float > > changes;
		for( size_t k = 0; k < knobs.size(); ++k )
			for( float v : knobs[ k ].values )
				if( v != knobs[ k ].get( best ) )
				{
					Params p           = best;
					knobs[ k ].get( p ) = v;
					candidates.push_back( p );
					changes.push_back( { k, v } );
				}
		const auto results = Evaluate( sets, candidates );
		Params combined    = best;
		std::vector< double > knobBest( knobs.size(), bestScore );
		size_t single      = candidates.size();
		double singleScore = bestScore;
		for( size_t c = 0; c < candidates.size(); ++c )
		{
			const double score = Objective( Total( results[ c ] ) );
			const auto [ k, v ] = changes[ c ];
			std::printf( "  %-20s %-6g %.3f\n", knobs[ k ].name, v, score );
			if( score > knobBest[ k ] )
			{
				knobBest[ k ]              = score;
				knobs[ k ].get( combined ) = v;
			}
			if( score > singleScore )
			{
				singleScore = score;
				single      = c;
			}
		}
		if( single == candidates.size() )
		{
			std::printf( "tour %d : aucune amélioration\n", round );
			break;
		}
		const double combinedScore = Objective( Total( Evaluate( sets, { combined } )[ 0 ] ) );
		if( combinedScore > singleScore )
		{
			best      = combined;
			bestScore = combinedScore;
		}
		else
		{
			best      = candidates[ single ];
			bestScore = singleScore;
		}
		std::printf( "tour %d : score %.3f\n", round, bestScore );
		PrintParams( knobs, best );
	}
	std::printf( "\n=== Meilleurs réglages\n" );
	PrintParams( knobs, best );
	Report( sets, Evaluate( sets, { best } )[ 0 ] );
	return 0;
}
