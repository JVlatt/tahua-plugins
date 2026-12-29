#include "Analyzer.h"
#include <algorithm>
#include <cmath>

namespace audiolink
{
static constexpr int PHASE_BINS        = 48;  // resolution of the beat phase histogram
static constexpr double ONSET_MEMORY    = 8.0;  // seconds of kick onsets used for the tempo
static constexpr double KICK_MEMORY     = 16.0; // seconds of on-grid kicks used to refine the tempo
static constexpr float GROOVE_LEARN_TIME   = 4.0f; // seconds of groove before its levels serve as reference
static constexpr float MUFFLED_KICK_DB     = 3.0f; // build-up: kick this far under its groove level...
static constexpr float FULL_FORCE          = 0.9f; // with kicks measured on the sound: full groove at this force or more
static constexpr float FORCE_RANGE_DB      = 12.0f;// kick force 0 this far under the strongest recent kicks
static constexpr float MUFFLED_CLICK_DB    = 8.0f; // muffled kick: click this far under the full kicks (vs body)
static constexpr double CALIBRATION_TIME = 10.0;

// --- BandTracker ---------------------------------------------------------------------------

void BandTracker::Reset()
{
	previous.clear();
	peakDb  = -140.0f;
	fluxAvg = fluxDev = 0.0f;
	armed    = true;
	firstBin = lastBin = -1;
}

void BandTracker::Process( const std::vector< float >& spectrum, float binHz, const Band& band, const Config& config,
                           float sensitivity, double time, float dt, float refractory, bool calibrating )
{
	const int count = (int)spectrum.size();
	int first = std::clamp( (int)std::floor( band.lowHz / binHz ), 1, count - 1 );
	int last  = std::clamp( (int)std::ceil( band.highHz / binHz ), first, count - 1 );
	if( first != firstBin || last != lastBin )
	{
		firstBin = first;
		lastBin  = last;
		previous.assign( spectrum.begin() + first, spectrum.begin() + last + 1 );
	}

	// Level: mean power of the bins. Flux: mean positive dB change of each bin since the last
	// frame. Working in dB makes the flux independent of the input gain. Bins are floored just
	// under the band's range, so a near-silent bin waking up cannot outweigh a loud kick.
	const float floorDb = peakDb - config.dynamicDb - 6.0f;
	double power        = 0.0;
	float rise          = 0.0f;
	for( int i = first; i <= last; ++i )
	{
		power += std::pow( 10.0, spectrum[ i ] / 10.0 );
		const float level = std::max( spectrum[ i ], floorDb );
		float& before     = previous[ i - first ];
		rise += std::max( 0.0f, level - before );
		before = level;
	}
	const int bins = last - first + 1;
	db   = 10.0f * (float)std::log10( std::max( power / bins, 1e-14 ) );
	flux = rise / bins;

	// Auto-gain: the band's recent peak maps to 1, `dynamicDb` below it to 0. The peak falls
	// slowly so a quieter mix is followed within seconds, but never below the gate: silence
	// must not be amplified into noise.
	const float fall = calibrating ? 10.0f : 1.5f;// dB per second
	peakDb = std::max( { db, peakDb - fall * dt, config.gateDb + config.dynamicDb } );
	norm   = db < config.gateDb ? 0.0f : std::clamp( ( db - ( peakDb - config.dynamicDb ) ) / config.dynamicDb, 0.0f, 1.0f );

	// Onset: the flux jumps well above its recent average. Sensitivity 0..1 lowers the margin.
	const float margin = 3.5f - 3.0f * sensitivity;
	threshold = fluxAvg + margin * fluxDev + 0.5f;
	onset     = false;
	if( flux < threshold )
		armed = true;
	else if( armed && db > config.gateDb && time - lastOnset >= refractory )
	{
		onset     = true;
		armed     = false;
		lastOnset = time;
	}
	const float a = 1.0f - std::exp( -dt / 0.6f );
	fluxAvg += ( flux - fluxAvg ) * a;
	fluxDev += ( std::abs( flux - fluxAvg ) - fluxDev ) * a;
}

// --- Analyzer ------------------------------------------------------------------------------

void Analyzer::Process( double time, const float* magnitudes, int count, float sampleRate, const Config& config, const Macros& macros,
                        const std::vector< KickHit >* hits )
{
	events = FrameEvents();
	if( !started )// the first scene starts with the first call, on whatever clock the caller uses
	{
		started    = true;
		sceneStart = time;
	}
	// Commands from the editor or the plugin parameters run here, so their events are not
	// wiped before the outputs see them.
	if( requests.tap )
		Tap( time );
	if( requests.drop )
		ForceDrop( time );
	if( requests.breakdown )
		ForceBreakdown( time, config );
	requests = Requests();
	bool kickBack = false;// a kick strong enough to say the kick is there came this frame

	if( magnitudes && count > 8 )
	{
		const float dt = lastTime < 0.0 ? 1.0f / 60.0f : (float)std::clamp( time - lastTime, 0.0, 0.5 );
		lastTime       = time;
		binHz          = ( sampleRate > 0.0f ? sampleRate : 48000.0f ) * 0.5f / count;
		spectrumDb.resize( count );
		for( int i = 0; i < count; ++i )
			spectrumDb[ i ] = 20.0f * std::log10( std::max( magnitudes[ i ], 1e-7f ) );

		const bool calibrating = Calibrating( time );
		const Band full        = { 30.0f, 16000.0f };
		const Band* ranges[ BAND_COUNT ]    = { &full, &config.kick, &config.bass, &config.hats, &config.lead };
		const float refractory[ BAND_COUNT ] = { 0.1f, 0.08f, 0.1f, 0.06f, 0.1f };
		for( int b = 0; b < BAND_COUNT; ++b )
		{
			bands[ b ].Process( spectrumDb, binHz, *ranges[ b ], config, macros.sensitivity, time, dt, refractory[ b ], calibrating );
			if( b != BAND_KICK )
				events.band[ b ] = bands[ b ].onset;
		}

		// Levels of the last two bars, their value over the last beat or so, and their typical
		// value in the full groove. A psytrance mix stays loud all along: what tells a
		// build-up is a muffled kick under rising highs; the drop, the full kick coming back.
		const float kickDb = bands[ BAND_KICK ].db;
		kickShort += ( kickDb - kickShort ) * ( 1.0f - std::exp( -dt / 1.0f ) );
		// How the highs move: percussion attacks make that movement uneven, a riser or a pad
		// keeps it even, and no highs keep it still. In dB, so the input gain does not matter.
		const float highs = bands[ BAND_HATS ].flux, highsA = 1.0f - std::exp( -dt / 1.5f );
		highsMean += ( highs - highsMean ) * highsA;
		highsSquare += ( highs * highs - highsSquare ) * highsA;
		percsRate += ( ( bands[ BAND_HATS ].onset ? 1.0f / std::max( dt, 1e-3f ) : 0.0f ) - percsRate ) * highsA;
		kickPeak = std::max( kickShort, kickPeak - 0.1f * dt );
		// The rest of the sound (mids and highs, without the kick): a general drop, not just a
		// kick left out.
		const float restDb = 0.5f * ( bands[ BAND_LEAD ].db + bands[ BAND_HATS ].db );
		restFast += ( restDb - restFast ) * ( 1.0f - std::exp( -dt / 0.2f ) );
		if( time - lastStrongKick < period )
			restKick += ( restDb - restKick ) * ( 1.0f - std::exp( -dt / 3.0f ) );
		// The kick level of the groove, learnt in the groove tier only.
		const bool fullGroove = scene == Scene::Groove && time - lastKick < period &&
		                        ( !grooveKnown || kickShort >= grooveKick - MUFFLED_KICK_DB );
		if( fullGroove )
		{
			// Learnt fast over the first seconds of groove, then slowly.
			const float a = grooveTime == 0.0f ? 1.0f : 1.0f - std::exp( -dt / ( grooveKnown ? 16.0f : 2.0f ) );
			grooveKick += ( kickDb - grooveKick ) * a;
			grooveTime += dt;
			grooveKnown = grooveTime >= GROOVE_LEARN_TIME;
		}

		// The learnt kick strength fades slowly (halves in ~2 min), so a softer kick in the
		// next track is accepted again.
		kickStrength *= std::exp( -dt / 200.0f );
		// Kick-band attacks: measured on the sound itself when it is there (to the sample,
		// with each kick's sub / punch / click), else read from the spectrum (replays of .taf).
		struct Attack
		{
			double time;
			float strength;
			const KickHit* hit;
		};
		std::vector< Attack > attacks;
		if( hits )
			for( const KickHit& h : *hits )
				attacks.push_back( { h.time, h.attack, &h } );
		else if( bands[ BAND_KICK ].onset )
			attacks.push_back( { time, bands[ BAND_KICK ].flux, nullptr } );

		for( const Attack& attack : attacks )
		{
			const double at  = attack.time;
			const float flux = attack.strength;
			// The hit's force against the kicks heard so far. The reference sinks 0.1 dB a second
			// while no kick comes, so a quieter next track is accepted in time.
			if( attack.hit && forceKnown )
			{
				const float body  = 10.0f * std::log10( std::pow( 10.0f, attack.hit->sub / 10.0f ) + std::pow( 10.0f, attack.hit->punch / 10.0f ) );
				const float ref   = forceRef - 0.1f * (float)std::max( 0.0, at - lastKick );
				const float force = std::clamp( 1.0f + ( body - ref ) / FORCE_RANGE_DB, 0.0f, 1.0f );
				// Every kick, on the grid or not (rolls): strong enough is all it takes.
				events.hitForce = force;
				events.anyKick  = events.anyKick || force >= tuning.anyKickForce;
				// A hit far under the kicks is not a kick for the tempo and the scenes: in a
				// breakdown, faint low-end hits still fall on the old grid and would end it.
				if( force < tuning.minKickForce )
					continue;
			}
			if( flux >= tuning.kickStrengthShare * kickStrength )
				lastStrongOnset = at;
			// Strong hits one beat apart (not a roll) but off the beat grid: the kick of another
			// track mixed in, or a shifted kick. Calm.
			if( hasBeat && attack.hit && events.hitForce >= tuning.shiftedForce )
			{
				const double position = BeatPosition( at );
				const double phase    = position - std::floor( position );
				const bool beatApart  = std::abs( at - lastStrongHit - period ) < 0.15 * period;
				strongHits.push_back( { at, beatApart && std::min( phase, 1.0 - phase ) > tuning.shiftedPhase } );
				lastStrongHit = at;
			}
			const double before = lastKick;
			OnKickOnset( at, flux );
			if( lastKick != before )
			{
				MeasureForce( attack.hit );
				// A kick strong enough to say the kick is there (bass notes on the grid are not).
				if( flux >= tuning.returnStrengthShare * kickStrength )
				{
					lastStrongKick = lastKick;
					kickBack       = true;
				}
			}
		}
	}

	if( time - lastEstimate >= 0.25 )
	{
		lastEstimate = time;
		EstimateTempo( time, config );
	}
	locked = lockScore > 0.45f && confidence >= tuning.minGridShare;
	AdvanceClock( time, config );
	UpdateScene( time, macros, kickBack );
}

// Force of an accepted kick, 0..1: its body (sub + punch peak) against the strongest kicks
// heard lately (1 = as strong, 0 = FORCE_RANGE_DB under). Muffled: it lost its click
// compared with the full kicks.
void Analyzer::MeasureForce( const KickHit* hit )
{
	if( !hit )// replay of a spectrum-only recording: the band level is all there is
	{
		events.kickForce = std::max( bands[ BAND_KICK ].norm, 0.02f );
		return;
	}
	const float body      = 10.0f * std::log10( std::pow( 10.0f, hit->sub / 10.0f ) + std::pow( 10.0f, hit->punch / 10.0f ) );
	const float clickness = hit->click - body;
	if( !forceKnown )
	{
		forceRef   = body;
		clickRef   = clickness;
		forceKnown = true;
	}
	// The reference follows the strongest kicks: up at once, down very slowly.
	forceRef += ( body - forceRef ) * ( body > forceRef ? 0.3f : 0.003f );
	if( body >= forceRef - 3.0f )
		clickRef += ( clickness - clickRef ) * 0.05f;
	events.kickForce   = std::max( std::clamp( 1.0f + ( body - forceRef ) / FORCE_RANGE_DB, 0.0f, 1.0f ), 0.02f );
	forceAvg           = haveForce ? forceAvg + ( events.kickForce - forceAvg ) * 0.35f : events.kickForce;
	haveForce          = true;
	events.kickMuffled = clickness < clickRef - MUFFLED_CLICK_DB;
}

void Analyzer::OnKickOnset( double time, float strength )
{
	onsets.push_back( { time, strength } );
	if( !hasBeat )
	{
		// No beat grid yet: every onset counts, the tempo estimate will sort them out.
		lastKick = time;
		events.band[ BAND_KICK ] = true;
		return;
	}

	// Distance to the nearest predicted beat. With a beat grid, onsets far from it are the
	// rolling bass between the kicks: ignore them.
	const double before = nextBeat - period;
	const double error  = ( time - before < nextBeat - time ) ? time - before : time - nextBeat;
	const bool grid     = confidence >= tuning.minGridShare;
	if( std::abs( error ) > ( grid ? 0.15 : 0.5 ) * period )
		return;
	// In a quiet passage the adaptive threshold sinks, and soft percussion would pass for
	// kicks: an onset must also reach a share of the strength of the recent real kicks.
	if( strength < tuning.kickStrengthShare * kickStrength )
		return;

	nextBeat += ( grid ? 0.1 : 0.5 ) * error;// nudge the phase towards the kick
	if( grid )
	{
		kicks.push_back( time );
		kickStrength = kickStrength > 0.0f ? kickStrength + ( strength - kickStrength ) * 0.05f : strength;
	}
	if( std::abs( error ) < 0.1 * period )
		lockScore += ( 1.0f - lockScore ) * 0.15f;
	lastKick = time;
	events.band[ BAND_KICK ] = true;
}

// Folds the onsets over one beat of `period` seconds into PHASE_BINS bins, weighted by their
// strength and recency. Returns how clearly one phase wins; `bins` receives the histogram.
float Analyzer::Fold( double time, double foldPeriod, std::vector< float >& bins ) const
{
	bins.assign( PHASE_BINS, 0.0f );
	for( const Onset& onset : onsets )
	{
		const double phase = onset.time / foldPeriod;
		const int bin      = (int)( ( phase - std::floor( phase ) ) * PHASE_BINS ) % PHASE_BINS;
		bins[ bin ] += onset.strength * (float)std::exp( -( time - onset.time ) / 4.0 );
	}
	float smoothed[ PHASE_BINS ];
	int top = 0;
	for( int i = 0; i < PHASE_BINS; ++i )
	{
		smoothed[ i ] = 0.5f * bins[ ( i + PHASE_BINS - 1 ) % PHASE_BINS ] + bins[ i ] + 0.5f * bins[ ( i + 1 ) % PHASE_BINS ];
		if( smoothed[ i ] > smoothed[ top ] )
			top = i;
	}
	// Score = how far the top phase stands above the next one. A tempo 4/3 of the real one
	// spreads kick + rolling bass evenly over three phases: high peaks, but no clear winner.
	float second = 0.0f;
	for( int i = 0; i < PHASE_BINS; ++i )
	{
		const int distance = std::min( std::abs( i - top ), PHASE_BINS - std::abs( i - top ) );
		if( distance > 3 )
			second = std::max( second, smoothed[ i ] );
	}
	return smoothed[ top ] - second;
}

void Analyzer::EstimateTempo( double time, const Config& config )
{
	while( !onsets.empty() && time - onsets.front().time > ONSET_MEMORY )
		onsets.pop_front();
	if( onsets.size() < 6 )
	{
		confidence = 0.0f;
		return;
	}
	// No strong onset lately (breakdown): keep the tempo and the grid running as they are, so
	// the returning kick lands on them. Strong onsets off the grid do count: after a cut, the
	// next track may start on another phase and the grid must follow it.
	if( hasBeat && time - lastStrongOnset > 2.0 * period )
		return;

	// The right tempo stacks every kick in the same phase bin; a wrong one smears them. The
	// kick is the strongest onset of each beat, so its bin also wins over the rolling bass,
	// which lands a quarter, a half and three quarters of a beat later.
	const float minBpm = std::min( config.minBpm, config.maxBpm - 1.0f );
	const float maxBpm = config.maxBpm;
	std::vector< float > bins;
	float bestBpm = minBpm, bestScore = -1.0f;
	auto search   = [ & ]( float from, float to, float step ) {
        for( float candidate = from; candidate <= to; candidate += step )
        {
            const float score = Fold( time, 60.0 / candidate, bins );
            if( score > bestScore )
            {
                bestScore = score;
                bestBpm   = candidate;
            }
        }
	};
	search( minBpm, maxBpm, 0.25f );
	const float coarse = bestBpm;
	search( coarse - 0.3f, coarse + 0.3f, 0.02f );

	double foldPeriod = 60.0 / bestBpm;
	confidence        = Share( time, foldPeriod, nullptr );
	if( confidence < tuning.minGridShare )
		return;

	// A DJ set keeps its tempo: a different one must be clear (a strong share of the onsets
	// on its beats) and steady for tuning.tempoChangeTime before it replaces the current one.
	if( std::abs( bestBpm - bpm ) > 1.5f && hasBeat )
	{
		if( confidence < tuning.tempoChangeShare )
			return;
		if( std::abs( bestBpm - pendingBpm ) > 1.0f )
		{
			pendingBpm   = bestBpm;
			pendingSince = time;
			return;
		}
		if( time - pendingSince < tuning.tempoChangeTime )
			return;
		kicks.clear();// they belong to the previous tempo
	}
	pendingBpm = 0.0f;

	// Refine with a line fit of the kicks on the grid against their beat numbers: much finer
	// than the histogram, which matters during a long breakdown where the grid runs alone.
	while( !kicks.empty() && time - kicks.front() > KICK_MEMORY )
		kicks.pop_front();
	if( kicks.size() >= 8 )
	{
		const double t0 = kicks.back();
		double sx = 0.0, sy = 0.0, sxx = 0.0, sxy = 0.0;
		for( double kick : kicks )
		{
			const double x = std::round( ( kick - t0 ) / foldPeriod );
			const double y = kick - t0;
			sx += x;
			sy += y;
			sxx += x * x;
			sxy += x * y;
		}
		const double n           = (double)kicks.size();
		const double denominator = n * sxx - sx * sx;
		if( denominator > 0.0 )
		{
			const double slope = ( n * sxy - sx * sy ) / denominator;
			if( std::abs( slope / foldPeriod - 1.0 ) < 0.01 )
				foldPeriod = slope;
		}
	}
	bpm    = (float)( 60.0 / foldPeriod );
	period = foldPeriod;

	// Beat grid from the peak of the onsets folded over the final period.
	double offset = 0.0;
	Share( time, period, &offset );
	const double grid = ( std::floor( ( time - offset ) / period ) + 1.0 ) * period + offset;// next grid beat
	if( !hasBeat )
	{
		hasBeat     = true;
		nextBeat    = grid;
		beatIndex   = 0;
		downbeatIndex = 0;
		emittedBeat = 0;
		return;
	}
	double error = grid - nextBeat;
	error -= std::round( error / period ) * period;
	nextBeat += 0.5 * error;
}

// Share of the onset strength that falls on the strongest beat phase for `foldPeriod`, and
// that phase as a time offset (beats at offset + k * foldPeriod).
float Analyzer::Share( double time, double foldPeriod, double* offset ) const
{
	std::vector< float > bins;
	Fold( time, foldPeriod, bins );
	int peak    = 0;
	float total = 0.0f, best = -1.0f;
	for( int i = 0; i < PHASE_BINS; ++i )
	{
		total += bins[ i ];
		const float smoothed = 0.5f * bins[ ( i + PHASE_BINS - 1 ) % PHASE_BINS ] + bins[ i ] + 0.5f * bins[ ( i + 1 ) % PHASE_BINS ];
		if( smoothed > best )
		{
			best = smoothed;
			peak = i;
		}
	}
	const float l = bins[ ( peak + PHASE_BINS - 1 ) % PHASE_BINS ], c = bins[ peak ], r = bins[ ( peak + 1 ) % PHASE_BINS ];
	const float sum = l + c + r;
	if( offset )// centre of mass of the three bins around the peak
		*offset = ( peak + 0.5 + ( sum > 0.0f ? ( r - l ) / sum : 0.0f ) ) / PHASE_BINS * foldPeriod;
	return total > 0.0f ? sum / total : 0.0f;
}

void Analyzer::AdvanceClock( double time, const Config& config )
{
	if( !hasBeat )
		return;
	while( time >= nextBeat )
	{
		++beatIndex;
		nextBeat += period;
		lockScore *= 0.93f;
	}

	// Fire the next beat early, by the anticipation, to make up for the audio latency.
	long long due = emittedBeat;
	if( nextBeat - time <= config.anticipationMs / 1000.0 )
		due = beatIndex + 1;
	else if( emittedBeat < beatIndex )
		due = beatIndex;
	if( due > emittedBeat )
	{
		emittedBeat = due;
		events.beat = true;
		events.bar  = ( ( due - downbeatIndex ) % 4 + 4 ) % 4 == 0;
	}
}

void Analyzer::SetDownbeat( double beatTime )
{
	const double before = nextBeat - period;
	downbeatIndex       = ( beatTime - before < nextBeat - beatTime ) ? beatIndex : beatIndex + 1;
	events.resync       = true;
}

void Analyzer::EnterScene( Scene next, double time )
{
	scene              = next;
	sceneStart         = time;
	events.sceneEntered = (int)next;
}

// Intensity tier (calm, groove, build-up), from the kick (there or not, its force, on the beat
// grid or not) and how the highs move (percussion attacks, or an even riser, or nothing). A calmer tier shows once wanted for `holdDownBeats`, a more intense one
// after `holdUpBeats`; a break (the kick missing) and the kick's return show at once.
void Analyzer::UpdateScene( double time, const Macros& macros, bool kickBackNow )
{
	while( !strongHits.empty() && time - strongHits.front().time > 8.0 * period )
		strongHits.pop_front();

	// The kick: missing once no strong kick for `breakBeats` and its level really fell.
	const double beatsSinceKick = ( time - lastStrongKick ) / period;
	const bool wasMissing       = kickMissing;
	// Or at once: an expected kick did not come and the rest of the sound dropped too.
	const bool kickCut = beatsSinceKick >= tuning.lateBeats && restFast < restKick - tuning.quietDb;
	kickCutHeld = kickCut || ( kickCutHeld && beatsSinceKick >= 1.0 );
	kickMissing = kickCutHeld ||
	              ( beatsSinceKick >= tuning.breakBeats && kickShort < ( grooveKnown ? grooveKick : kickPeak ) - tuning.breakKickDb );
	if( kickMissing && !wasMissing )
	{
		kickMissingSince = lastStrongKick;
		buildBeforeGap   = scene == Scene::Build || pendingScene == Scene::Build;// the cut before a drop
		sceneBeforeGap   = scene;
	}
	if( !macros.autoScenes )
		return;

	int shifted = 0;
	for( const StrongHit& h : strongHits )
		shifted += h.shifted ? 1 : 0;
	const bool offGrid = strongHits.size() >= 4 && shifted * 2 >= (int)strongHits.size();

	const float force        = KickForceAverage();
	const bool highsOn = highsMean >= tuning.highsMove;
	const bool percsOn = std::sqrt( std::max( 0.0f, highsSquare - highsMean * highsMean ) ) >= tuning.percsSpread;
	const bool dense   = percsRate * period >= tuning.densePercs;

	Scene want;
	if( time < forcedUntil || offGrid || kickMissing )
		want = Scene::Calm;
	else if( !percsOn )// a kick without percussion: under a riser it builds up (until the break), alone it is calm
		want = highsOn || ( scene == Scene::Build && highsMean >= 0.33f * tuning.highsMove ) ? Scene::Build : Scene::Calm;
	else if( ( !highsOn && !dense ) || force < tuning.calmForce )// sparse percussion, or a soft kick
		want = Scene::Calm;
	else
		want = Scene::Groove;

	// The kick back: the drop (at full force after the cut of a build-up, or after a long gap)
	// restarts the bar on that kick and the groove; after a short break the tier from before it
	// comes back. Decided on the first strong kick back.
	// The break shows at once: the kick cut with the sound dropping, or really gone (not just
	// muffled) for a bar.
	bool now = kickMissing && time >= forcedUntil && scene > Scene::Calm &&
	           ( kickCut || ( beatsSinceKick >= 4.0 && kickShort < kickPeak - tuning.goneKickDb ) );
	if( wasMissing && !kickMissing )
	{
		const double gapBeats = ( lastStrongKick - kickMissingSince ) / period;
		dropChanceUntil       = time;
		dropChance = scene == Scene::Build || buildBeforeGap || ( scene <= Scene::Calm && gapBeats >= tuning.dropGapBeats );
		if( time >= forcedUntil && !offGrid )
		{
			// After a build-up's cut, a full kick is the drop: the groove. After a short break, the
			// tier from before it; after a long one, what is heard now.
			if( buildBeforeGap && events.kickForce >= FULL_FORCE )
				want = Scene::Groove;
			else if( gapBeats < tuning.dropGapBeats )
				want = sceneBeforeGap;
			now = true;
		}
	}
	if( grooveKnown && dropChance && time <= dropChanceUntil && kickBackNow && !offGrid && events.kickForce >= FULL_FORCE &&
	    time >= forcedUntil )
	{
		dropChance = false;
		SetDownbeat( lastKick );
		want = Scene::Groove;
		now  = true;
	}

	if( want == scene )
	{
		pendingScene      = want;
		pendingSceneSince = time;
		return;
	}
	if( want != pendingScene )
	{
		pendingScene      = want;
		pendingSceneSince = time;
	}
	const double hold = (int)want < (int)scene ? tuning.holdDownBeats : tuning.holdUpBeats;
	if( now || ( time - pendingSceneSince ) / period >= hold )
		EnterScene( want, time );
}

void Analyzer::Tap( double time )
{
	while( !taps.empty() && time - taps.back() > 2.5 )
		taps.clear();
	taps.push_back( time );
	if( taps.size() > 8 )
		taps.pop_front();
	if( taps.size() >= 2 )
	{
		bpm    = std::clamp( (float)( 60.0 * ( taps.size() - 1 ) / ( taps.back() - taps.front() ) ), 40.0f, 250.0f );
		period = 60.0 / bpm;
	}
	// The tap is beat 1 of a bar.
	hasBeat       = true;
	beatIndex     = beatIndex + 1;
	nextBeat      = time + period;
	downbeatIndex = beatIndex;
	emittedBeat   = beatIndex;
	events.resync = true;
}

void Analyzer::ForceDrop( double time )
{
	if( hasBeat )
		SetDownbeat( time );
	lastKick = lastStrongKick = time;// grace period: the kick has time to come back
	forcedUntil  = -1.0;
	pendingScene = Scene::Groove;
	EnterScene( Scene::Groove, time );
}

void Analyzer::ForceBreakdown( double time, const Config& config )
{
	forcedUntil  = time + config.breakdownBeats * period;// the kick does not end it before
	pendingScene = Scene::Calm;
	EnterScene( Scene::Calm, time );
}

void Analyzer::Calibrate( double time )
{
	calibrateUntil = time + CALIBRATION_TIME;
	for( BandTracker& band : bands )
		band.Reset();
	forceKnown = false;// the next kicks set the force reference again
}

double Analyzer::BeatPosition( double time ) const
{
	if( !hasBeat )
		return 0.0;
	const double phase = 1.0 - ( nextBeat - time ) / period;
	return (double)( beatIndex - downbeatIndex ) + phase;
}

}//End namespace audiolink
