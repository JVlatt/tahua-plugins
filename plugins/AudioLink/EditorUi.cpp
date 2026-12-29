#include "EditorUi.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <utility>
#include <imgui.h>
#include <imgui_stdlib.h>
#include <implot.h>

namespace audiolink
{
static const char* const BAND_NAMES[ BAND_COUNT ] = { "Énergie", "Kick", "Basse", "Hats", "Lead" };
static const ImVec4 BAND_COLORS[ BAND_COUNT ]     = {
    { 0.85f, 0.85f, 0.85f, 1.0f },// energy
    { 1.00f, 0.30f, 0.30f, 1.0f },// kick
    { 1.00f, 0.65f, 0.20f, 1.0f },// bass
    { 0.30f, 0.85f, 1.00f, 1.0f },// hats
    { 0.75f, 0.45f, 1.00f, 1.0f },// lead
};
static constexpr double PHASE_BOTTOM = 1.30;// phase strip, above the curves (which go to 1)
static constexpr double PHASE_TOP    = 1.45;
static const ImVec4 SCENE_COLORS[ SCENE_COUNT ] = {
	{ 0.30f, 0.80f, 0.85f, 1.0f },// calm
	{ 0.35f, 0.35f, 0.40f, 1.0f },// groove
	{ 0.95f, 0.65f, 0.15f, 1.0f },// build-up
};

static Band* ConfigBand( Config& c, int id )
{
	switch( id )
	{
	case BAND_KICK: return &c.kick;
	case BAND_BASS: return &c.bass;
	case BAND_HATS: return &c.hats;
	case BAND_LEAD: return &c.lead;
	default: return nullptr;
	}
}

void EditorUi::MarkChanged()
{
	changed = true;
}

void EditorUi::Draw( Engine& engine )
{
	const Snapshot live = engine.GetSnapshot();
	// Reload the local copy when the engine or its preset changed behind our back.
	if( &engine != engineShown || live.presetSlot != slot )
	{
		engineShown = &engine;
		slot        = live.presetSlot;
		config      = engine.GetConfig();
		dirty       = false;
	}
	changed = false;

	const ImGuiViewport* viewport = ImGui::GetMainViewport();
	ImGui::SetNextWindowPos( viewport->WorkPos );
	ImGui::SetNextWindowSize( viewport->WorkSize );
	ImGui::Begin( "AudioLink", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus );

	// AL_REPLAY=<file>[|<seconds>] (test tools): open in replay on that recording.
	if( const char* start = std::exchange( replayRequest, nullptr ) )
	{
		const std::string request = start;
		const size_t bar          = request.find( '|' );
		replayMode                = true;
		recordings                = { request.substr( 0, bar ) };
		recordingIndex            = 0;
		replay.Load( recordings[ 0 ], config );
		replaySeek = bar == std::string::npos ? 0.0 : std::atof( request.c_str() + bar + 1 );
	}
	if( replaySeek >= 0.0 && replay.Ready() )
		replay.Seek( std::exchange( replaySeek, -1.0 ) );

	DrawReplayBar();
	// In replay, everything below shows the recording at the play position.
	const bool replaying = replayMode && replay.Ready();
	const Snapshot s     = replaying ? replay.At( replay.Position(), live ) : live;

	DrawHeader( engine, s, replaying );
	DrawSpectrum( s );
	DrawTimeline( s );
	if( ImGui::BeginTabBar( "tabs" ) )
	{
		if( ImGui::BeginTabItem( "Sorties OSC" ) )
		{
			DrawOutputs( engine, s );
			ImGui::EndTabItem();
		}
		if( ImGui::BeginTabItem( "Réglages" ) )
		{
			DrawSettings( s );
			ImGui::EndTabItem();
		}
		ImGui::EndTabBar();
	}
	ImGui::End();

	// Edits apply at once; the preset file is written a second after the last one.
	if( changed )
	{
		engine.SetConfig( config );
		dirty      = true;
		dirtySince = Now();
	}
	if( dirty && Now() - dirtySince > 1.0 )
	{
		engine.SavePreset();
		dirty = false;
	}
}

void EditorUi::DrawHeader( Engine& engine, const Snapshot& s, bool replaying )
{
	// Tempo.
	ImGui::BeginGroup();
	ImGui::SetWindowFontScale( 2.0f );
	const ImVec4 tempoColor = s.locked ? ImVec4( 0.4f, 1.0f, 0.5f, 1.0f ) : ImVec4( 1.0f, 0.7f, 0.3f, 1.0f );
	if( s.hasTempo )
		ImGui::TextColored( tempoColor, "%.1f BPM", s.bpm );
	else
		ImGui::TextDisabled( "--- BPM" );
	ImGui::SetWindowFontScale( 1.0f );
	const char* state = s.locked ? "calé" : ( s.hasTempo && s.scene <= Scene::Calm ) ? "tempo gardé" : "recherche...";
	ImGui::TextDisabled( "%s  confiance %d%%", state, (int)( s.confidence * 100.0f ) );
	ImGui::TextDisabled( "Kick : force %.2f%s", s.kickForce, s.kickMuffled ? " (étouffé)" : "" );
	ImGui::EndGroup();
	ImGui::SameLine( 0.0f, 24.0f );

	// Beat in bar: four dots, the current one lit and fading over the beat.
	{
		const float r      = ImGui::GetTextLineHeight() * 0.6f;
		const ImVec2 start = ImGui::GetCursorScreenPos();
		ImDrawList* draw   = ImGui::GetWindowDrawList();
		const double pos   = s.beatPosition;
		const int beat     = ( ( (int)std::floor( pos ) % 4 ) + 4 ) % 4;
		const float fade   = 1.0f - (float)( pos - std::floor( pos ) );
		for( int i = 0; i < 4; ++i )
		{
			const ImVec2 c( start.x + r + i * r * 2.8f, start.y + r * 2.0f );
			ImVec4 col = i == 0 ? ImVec4( 1.0f, 0.3f, 0.3f, 1.0f ) : ImVec4( 0.9f, 0.9f, 0.9f, 1.0f );
			col.w      = ( s.hasTempo && i == beat ) ? 0.25f + 0.75f * fade : 0.15f;
			draw->AddCircleFilled( c, r, ImGui::GetColorU32( col ) );
		}
		ImGui::Dummy( ImVec2( r * 2.8f * 4.0f, r * 4.0f ) );
	}
	ImGui::SameLine( 0.0f, 24.0f );

	// Scene.
	ImGui::BeginGroup();
	ImGui::PushStyleColor( ImGuiCol_Button, SCENE_COLORS[ (int)s.scene ] );
	ImGui::PushStyleColor( ImGuiCol_ButtonHovered, SCENE_COLORS[ (int)s.scene ] );
	ImGui::PushStyleColor( ImGuiCol_ButtonActive, SCENE_COLORS[ (int)s.scene ] );
	ImGui::Button( SceneName( s.scene ), ImVec2( 140.0f * ImGui::GetIO().FontGlobalScale, 0.0f ) );
	ImGui::PopStyleColor( 3 );
	const double beatsInScene = s.hasTempo ? ( s.time - s.sceneStart ) * s.bpm / 60.0 : 0.0;
	ImGui::TextDisabled( "depuis %d temps", (int)beatsInScene );
	ImGui::EndGroup();
	ImGui::SameLine( 0.0f, 24.0f );

	// Live controls (also MIDI-mappable as plugin parameters in Resolume).
	ImGui::BeginGroup();
	if( replaying )// these act on the live sound, not on the recording
		ImGui::BeginDisabled();
	if( ImGui::Button( "Tap / Resync" ) )
		engine.Tap();
	ImGui::SetItemTooltip( "Marque le temps 1. Plusieurs taps règlent aussi le tempo." );
	ImGui::SameLine();
	if( ImGui::Button( "Drop !" ) )
		engine.ForceDrop();
	ImGui::SameLine();
	if( ImGui::Button( "Calme !" ) )
		engine.ForceBreakdown();
	ImGui::SameLine();
	if( s.calibrating )
		ImGui::BeginDisabled();
	if( ImGui::Button( s.calibrating ? "Calibration..." : "Calibrer" ) )
		engine.Calibrate();
	if( s.calibrating )
		ImGui::EndDisabled();
	ImGui::SetItemTooltip( "Pendant 10 s, les niveaux s'adaptent vite au son qui arrive. À lancer à la balance." );
	ImGui::SameLine();
	if( s.recording )
	{
		ImGui::PushStyleColor( ImGuiCol_Button, ImVec4( 0.8f, 0.15f, 0.15f, 1.0f ) );
		char label[ 64 ];
		std::snprintf( label, sizeof( label ), "Stop (%d s)###rec", (int)s.recordingSeconds );
		if( ImGui::Button( label ) )
			engine.SetRecording( false );
		ImGui::PopStyleColor();
	}
	else if( ImGui::Button( "Enregistrer###rec" ) )
		engine.SetRecording( true );
	ImGui::SetItemTooltip( "Enregistre le son (.wav) et les spectres (.taf) dans Documents/Tahua/AudioLink/recordings." );
	if( replaying )
		ImGui::EndDisabled();

	ImGui::TextDisabled( "Sensibilité %.2f   Intensité %.2f   %s%s%s", s.macros.sensitivity, s.macros.intensity,
	                     s.macros.autoScenes ? "Scènes auto" : "Scènes manuelles", s.macros.freeze ? "   FIGÉ" : "",
	                     s.macros.bypass ? "   BYPASS" : "" );
	const Diagnostics& d = s.diagnostics;
	const ImVec4 red( 1.0f, 0.3f, 0.3f, 1.0f );
	const float levelDb = 20.0f * std::log10( std::max( d.fftMax, 1e-7f ) );
	if( !d.rendered )
		ImGui::TextColored( red, "Resolume ne fait pas tourner le plugin : mets-le sur la composition (ou un calque qui joue) et laisse-le actif." );
	else if( d.audioRate < 1.0f )
		ImGui::TextColored( red, "Aucun son capté : %s", d.status.c_str() );
	else if( levelDb < -100.0f )
		ImGui::TextColored( red, "Silence complet sur ce périphérique : choisis celui où passe la musique, en haut à droite." );
	ImGui::TextDisabled( "Audio : %s · rendu %.0f i/s · %.0f spectres/s · pic %.0f dB", d.status.c_str(), d.renderRate,
	                     d.audioRate, levelDb );
	ImGui::EndGroup();

	// Preset (right side).
	ImGui::SameLine( 0.0f, 24.0f );
	ImGui::BeginGroup();
	ImGui::SetNextItemWidth( 340.0f );
	char presetLabel[ 16 ];
	std::snprintf( presetLabel, sizeof( presetLabel ), "Preset %d", slot );
	if( ImGui::BeginCombo( "##slot", presetLabel ) )
	{
		for( int i = 1; i <= 8; ++i )
		{
			char item[ 16 ];
			std::snprintf( item, sizeof( item ), "Preset %d", i );
			if( ImGui::Selectable( item, i == slot ) && i != slot )
			{
				if( dirty )
					engine.SavePreset();
				engine.LoadPreset( i );
			}
		}
		ImGui::EndCombo();
	}
	ImGui::SetNextItemWidth( 340.0f );
	if( ImGui::InputText( "##name", &config.name ) )
		MarkChanged();

	// Audio device: an input, or an output listened to in loopback.
	auto label = []( const AudioDevice& device ) {
		if( device.name.empty() )
			return std::string( "Entrée par défaut de Windows" );
		return std::string( device.output ? "Sortie : " : "Entrée : " ) + device.name;
	};
	const AudioDevice current = engine.GetDevice();
	ImGui::SetNextItemWidth( 340.0f );
	if( ImGui::BeginCombo( "##device", label( current ).c_str() ) )
	{
		if( !devicesListed )// enumerate once per opening: it talks to the audio driver
		{
			devices       = Engine::ListDevices();
			devicesListed = true;
		}
		if( ImGui::Selectable( label( AudioDevice() ).c_str(), current.name.empty() ) )
			engine.SetDevice( AudioDevice() );
		for( const AudioDevice& item : devices )
		{
			const bool selected = item.name == current.name && item.output == current.output;
			if( ImGui::Selectable( label( item ).c_str(), selected ) && !selected )
				engine.SetDevice( item );
		}
		ImGui::EndCombo();
	}
	else
		devicesListed = false;
	ImGui::SetItemTooltip( "Son analysé.\nEntrée : carte son, micro, Voicemeeter Out...\nSortie : ce qui est joué sur ce périphérique (loopback)." );
	ImGui::Checkbox( "Toujours au premier plan", &alwaysOnTop );
	ImGui::EndGroup();
	ImGui::Separator();
}

void EditorUi::DrawSpectrum( const Snapshot& s )
{
	ImGui::TextDisabled( "Spectre - glisse les bords de la bande choisie :" );
	ImGui::SameLine();
	for( int b = BAND_KICK; b < BAND_COUNT; ++b )
	{
		ImGui::PushStyleColor( ImGuiCol_Text, BAND_COLORS[ b ] );
		ImGui::RadioButton( BAND_NAMES[ b ], &editedBand, b );
		ImGui::PopStyleColor();
		ImGui::SameLine();
	}
	ImGui::NewLine();

	const int count = (int)s.spectrumDb.size();
	if( count > 0 )
	{
		const float top = *std::max_element( s.spectrumDb.begin() + 1, s.spectrumDb.end() );
		spectrumTopDb   = std::max( top, spectrumTopDb - 0.3f );// slow fall keeps the axis steady
	}
	const double yMax = spectrumTopDb + 6.0;
	const double yMin = std::min( (double)config.gateDb - 10.0, yMax - 60.0 );

	if( !ImPlot::BeginPlot( "##spectrum", ImVec2( -1.0f, 200.0f ), ImPlotFlags_NoMenus | ImPlotFlags_NoBoxSelect | ImPlotFlags_NoLegend ) )
		return;
	ImPlot::SetupAxes( nullptr, "dB", ImPlotAxisFlags_Lock, ImPlotAxisFlags_Lock );
	ImPlot::SetupAxisScale( ImAxis_X1, ImPlotScale_Log10 );
	ImPlot::SetupAxisLimits( ImAxis_X1, 20.0, 20000.0, ImPlotCond_Always );
	ImPlot::SetupAxisLimits( ImAxis_Y1, yMin, yMax, ImPlotCond_Always );

	// Band areas, with their current level as a horizontal line.
	ImDrawList* draw = ImPlot::GetPlotDrawList();
	ImPlot::PushPlotClipRect();
	for( int b = BAND_KICK; b < BAND_COUNT; ++b )
	{
		const Band* band = ConfigBand( config, b );
		ImVec4 fill      = BAND_COLORS[ b ];
		fill.w           = b == editedBand ? 0.18f : 0.07f;
		const ImVec2 p0  = ImPlot::PlotToPixels( band->lowHz, yMax );
		const ImVec2 p1  = ImPlot::PlotToPixels( band->highHz, yMin );
		draw->AddRectFilled( p0, p1, ImGui::GetColorU32( fill ) );
		const ImVec2 l0 = ImPlot::PlotToPixels( band->lowHz, s.bandDb[ b ] );
		const ImVec2 l1 = ImPlot::PlotToPixels( band->highHz, s.bandDb[ b ] );
		draw->AddLine( l0, l1, ImGui::GetColorU32( BAND_COLORS[ b ] ), 2.0f );
	}
	ImPlot::PopPlotClipRect();

	if( count > 1 )
	{
		static std::vector< float > xs;
		xs.resize( count - 1 );
		for( int i = 1; i < count; ++i )// a replay gives its own (log-spaced) frequencies
			xs[ i - 1 ] = s.spectrumHz.size() == s.spectrumDb.size() ? s.spectrumHz[ i ] : i * s.binHz;
		ImPlot::SetNextFillStyle( ImVec4( 0.4f, 0.8f, 1.0f, 1.0f ), 0.25f );
		ImPlot::PlotShaded( "##fill", xs.data(), s.spectrumDb.data() + 1, count - 1, -INFINITY );
		ImPlot::SetNextLineStyle( ImVec4( 0.6f, 0.9f, 1.0f, 1.0f ) );
		ImPlot::PlotLine( "##line", xs.data(), s.spectrumDb.data() + 1, count - 1 );
	}

	Band* band   = ConfigBand( config, editedBand );
	double low   = band->lowHz;
	double high  = band->highHz;
	double gate  = config.gateDb;
	if( ImPlot::DragLineX( 1, &low, BAND_COLORS[ editedBand ], 2.0f ) )
	{
		band->lowHz = (float)std::clamp( low, 20.0, (double)band->highHz - 5.0 );
		MarkChanged();
	}
	if( ImPlot::DragLineX( 2, &high, BAND_COLORS[ editedBand ], 2.0f ) )
	{
		band->highHz = (float)std::clamp( high, (double)band->lowHz + 5.0, 20000.0 );
		MarkChanged();
	}
	if( ImPlot::DragLineY( 3, &gate, ImVec4( 1.0f, 1.0f, 1.0f, 0.5f ), 1.0f ) )
	{
		config.gateDb = (float)gate;
		MarkChanged();
	}
	ImPlot::TagY( gate, ImVec4( 0.4f, 0.4f, 0.4f, 1.0f ), "seuil" );
	ImPlot::EndPlot();
}

// Detected phases as a labelled strip along the top of the current plot (y PHASE_BOTTOM to
// PHASE_TOP, x = frame time - origin): one coloured block per phase, its name where it fits.
void EditorUi::DrawPhaseStrip( const std::vector< HistoryFrame >& frames, double origin )
{
	ImDrawList* draw = ImPlot::GetPlotDrawList();
	ImPlot::PushPlotClipRect();
	const ImPlotRect limits = ImPlot::GetPlotLimits();
	size_t start            = 0;
	for( size_t i = 1; i <= frames.size(); ++i )
	{
		if( i < frames.size() && frames[ i ].scene == frames[ start ].scene )
			continue;
		const int scene  = std::clamp( (int)frames[ start ].scene, 0, SCENE_COUNT - 1 );
		const double x0  = std::max( frames[ start ].time - origin, limits.X.Min );
		const double x1  = std::min( ( i < frames.size() ? frames[ i ].time : frames.back().time ) - origin, limits.X.Max );
		const ImVec2 p0  = ImPlot::PlotToPixels( x0, PHASE_TOP );
		const ImVec2 p1  = ImPlot::PlotToPixels( x1, PHASE_BOTTOM );
		ImVec4 color     = SCENE_COLORS[ scene ];
		color.w          = 0.85f;
		draw->AddRectFilled( p0, p1, ImGui::GetColorU32( color ) );
		const char* name = SceneName( (Scene)scene );
		const ImVec2 size = ImGui::CalcTextSize( name );
		if( p1.x - p0.x > size.x + 6.0f )
			draw->AddText( ImVec2( p0.x + 3.0f, ( p0.y + p1.y - size.y ) * 0.5f ), IM_COL32( 255, 255, 255, 255 ), name );
		start = i;
	}
	ImPlot::PopPlotClipRect();
}

void EditorUi::DrawTimeline( const Snapshot& s )
{
	ImGui::TextDisabled( "Courbes :" );
	for( int b = 0; b < BAND_COUNT; ++b )
	{
		ImGui::SameLine();
		ImGui::PushStyleColor( ImGuiCol_Text, BAND_COLORS[ b ] );
		ImGui::Checkbox( BAND_NAMES[ b ], &showBand[ b ] );
		ImGui::PopStyleColor();
	}
	ImGui::SameLine( 0.0f, 24.0f );
	ImGui::SetNextItemWidth( 160.0f );
	ImGui::SliderFloat( "##window", &timelineSeconds, 4.0f, (float)HISTORY_SECONDS, "%.0f s affichées" );

	if( !ImPlot::BeginPlot( "##timeline", ImVec2( -1.0f, 240.0f ), ImPlotFlags_NoMenus | ImPlotFlags_NoBoxSelect | ImPlotFlags_NoLegend ) )
		return;
	ImPlot::SetupAxes( nullptr, nullptr, ImPlotAxisFlags_Lock, ImPlotAxisFlags_Lock | ImPlotAxisFlags_NoTickLabels );
	ImPlot::SetupAxisLimits( ImAxis_X1, -timelineSeconds, 0.0, ImPlotCond_Always );
	ImPlot::SetupAxisLimits( ImAxis_Y1, 0.0, PHASE_TOP, ImPlotCond_Always );

	const int n = (int)s.history.size();
	std::vector< float > xs( n ), ys( n );
	for( int i = 0; i < n; ++i )
		xs[ i ] = (float)( s.history[ i ].time - s.time );

	// Tiers as background colour (not the groove, the usual state).
	for( int scene = 0; scene < SCENE_COUNT; ++scene )
	{
		if( scene == (int)Scene::Groove )
			continue;
		for( int i = 0; i < n; ++i )
			ys[ i ] = s.history[ i ].scene == scene ? 1.25f : 0.0f;
		ImPlot::SetNextFillStyle( SCENE_COLORS[ scene ], 0.18f );
		ImPlot::PlotShaded( SceneName( (Scene)scene ), xs.data(), ys.data(), n, 0.0 );
	}
	DrawPhaseStrip( s.history, s.time );

	// Beat grid: bar starts brighter than beats.
	std::vector< double > bars, beats, kicks, hats;
	for( const Marker& m : s.markers )
	{
		const double x = m.time - s.time;
		switch( m.kind )
		{
		case MARKER_BAR: bars.push_back( x ); break;
		case MARKER_BEAT: beats.push_back( x ); break;
		case MARKER_KICK: kicks.push_back( x ); break;
		case MARKER_HAT: hats.push_back( x ); break;
		}
	}
	ImPlot::SetNextLineStyle( ImVec4( 1.0f, 1.0f, 1.0f, 0.12f ) );
	ImPlot::PlotInfLines( "##beats", beats.data(), (int)beats.size() );
	ImPlot::SetNextLineStyle( ImVec4( 1.0f, 1.0f, 1.0f, 0.4f ), 1.5f );
	ImPlot::PlotInfLines( "##bars", bars.data(), (int)bars.size() );

	for( int b = 0; b < BAND_COUNT; ++b )
	{
		if( !showBand[ b ] )
			continue;
		for( int i = 0; i < n; ++i )
			ys[ i ] = s.history[ i ].band[ b ];
		ImPlot::SetNextLineStyle( BAND_COLORS[ b ], b == BAND_ENERGY ? 1.0f : 1.6f );
		ImPlot::PlotLine( BAND_NAMES[ b ], xs.data(), ys.data(), n );
	}

	auto markers = [ & ]( const char* id, const std::vector< double >& times, float y, const ImVec4& color ) {
		std::vector< double > at( times.size(), y );
		ImPlot::SetNextMarkerStyle( ImPlotMarker_Circle, 4.0f, color, 0.0f );
		ImPlot::PlotScatter( id, times.data(), at.data(), (int)times.size() );
	};
	markers( "##kicks", kicks, 1.18f, BAND_COLORS[ BAND_KICK ] );
	markers( "##hats", hats, 1.10f, BAND_COLORS[ BAND_HATS ] );
	ImPlot::EndPlot();

	// Kick lane: one bar per kick, as high as its force; orange when it lost its click.
	if( ImPlot::BeginPlot( "##kicklane", ImVec2( -1.0f, 70.0f ), ImPlotFlags_CanvasOnly | ImPlotFlags_NoInputs ) )
	{
		ImPlot::SetupAxes( nullptr, nullptr, ImPlotAxisFlags_NoDecorations | ImPlotAxisFlags_Lock,
		                   ImPlotAxisFlags_NoDecorations | ImPlotAxisFlags_Lock );
		ImPlot::SetupAxisLimits( ImAxis_X1, -timelineSeconds, 0.0, ImPlotCond_Always );
		ImPlot::SetupAxisLimits( ImAxis_Y1, 0.0, 1.05, ImPlotCond_Always );
		ImDrawList* draw = ImPlot::GetPlotDrawList();
		ImPlot::PushPlotClipRect();
		const ImU32 full    = ImGui::GetColorU32( BAND_COLORS[ BAND_KICK ] );
		const ImU32 muffled = ImGui::GetColorU32( ImVec4( 1.0f, 0.65f, 0.2f, 1.0f ) );
		for( const Marker& m : s.markers )
			if( m.kind == MARKER_KICK )
			{
				const ImVec2 bottom = ImPlot::PlotToPixels( m.time - s.time, 0.0 );
				const ImVec2 top    = ImPlot::PlotToPixels( m.time - s.time, m.value );
				draw->AddLine( bottom, top, m.muffled ? muffled : full, 3.0f );
			}
		ImPlot::PopPlotClipRect();
		ImPlot::EndPlot();
	}
}

void EditorUi::DrawOutputs( Engine& engine, const Snapshot& s )
{
	ImGui::TextDisabled( "Chaque sortie envoie une valeur entre Min et Max à une adresse OSC de Resolume (mode « Edit OSC » d'Arena pour la trouver)." );
	int removeIndex = -1;
	for( int i = 0; i < (int)config.outputs.size(); ++i )
	{
		Output& o = config.outputs[ i ];
		ImGui::PushID( i );

		if( ImGui::Checkbox( "##on", &o.enabled ) )
			MarkChanged();
		ImGui::SameLine();
		const bool open = ImGui::TreeNodeEx( "##node", ImGuiTreeNodeFlags_AllowOverlap | ImGuiTreeNodeFlags_SpanAvailWidth, "%s", "" );
		ImGui::SameLine();
		ImGui::SetNextItemWidth( 200.0f );
		if( ImGui::InputText( "##name", &o.name ) )
			MarkChanged();
		ImGui::SameLine();
		ImGui::TextDisabled( "%s · %s", SourceName( o.source ), ModeName( o.mode ) );
		ImGui::SameLine( 520.0f );
		const float value = i < (int)s.outputs.size() ? s.outputs[ i ] : 0.0f;
		ImGui::ProgressBar( value, ImVec2( 200.0f, 0.0f ), "" );
		ImGui::SameLine();
		if( ImGui::SmallButton( "Test" ) )
			engine.TestOutput( i );
		ImGui::SameLine();
		if( ImGui::SmallButton( "Supprimer" ) )
			removeIndex = i;

		if( open )
		{
			ImGui::SetNextItemWidth( 420.0f );
			if( ImGui::InputText( "Adresse OSC", &o.address ) )
				MarkChanged();

			ImGui::SetNextItemWidth( 200.0f );
			if( ImGui::BeginCombo( "Source", SourceName( o.source ) ) )
			{
				for( int k = 0; k < (int)Source::Count; ++k )
					if( ImGui::Selectable( SourceName( (Source)k ), (int)o.source == k ) )
					{
						const bool toIntensity = (Source)k == Source::Intensity && o.source != Source::Intensity;
						o.source               = (Source)k;
						if( !IsContinuous( o.source ) && o.mode == Mode::Follow )
							o.mode = Mode::Pulse;
						if( toIntensity )// a level per scene, changing smoothly
						{
							const float levels[ SCENE_COUNT ] = { 0.1f, 0.5f, 1.0f };
							std::copy( levels, levels + SCENE_COUNT, o.scene );
							o.mode      = Mode::Follow;
							o.attackMs  = 300.0f;
							o.releaseMs = 1500.0f;
						}
						MarkChanged();
					}
				ImGui::EndCombo();
			}
			ImGui::SameLine();
			ImGui::SetNextItemWidth( 160.0f );
			if( ImGui::BeginCombo( "Mode", ModeName( o.mode ) ) )
			{
				for( int k = 0; k < (int)Mode::Count; ++k )
				{
					if( (Mode)k == Mode::Follow && !IsContinuous( o.source ) )
						continue;
					if( ImGui::Selectable( ModeName( (Mode)k ), (int)o.mode == k ) )
					{
						o.mode = (Mode)k;
						MarkChanged();
					}
				}
				ImGui::EndCombo();
			}
			if( o.source == Source::Custom )
			{
				ImGui::SetNextItemWidth( 300.0f );
				if( ImGui::DragFloatRange2( "Bande (Hz)", &o.custom.lowHz, &o.custom.highHz, 5.0f, 20.0f, 20000.0f, "%.0f Hz", "%.0f Hz" ) )
					MarkChanged();
			}

			ImGui::SetNextItemWidth( 300.0f );
			if( ImGui::DragFloatRange2( "Min / Max", &o.minValue, &o.maxValue, 0.005f, -1.0f, 2.0f, "%.3f", "%.3f" ) )
				MarkChanged();
			if( o.mode == Mode::Follow )
			{
				ImGui::SetNextItemWidth( 200.0f );
				changed |= ImGui::SliderFloat( "Attaque", &o.attackMs, 0.0f, 500.0f, "%.0f ms" );
				ImGui::SameLine();
				ImGui::SetNextItemWidth( 200.0f );
				changed |= ImGui::SliderFloat( "Relâche", &o.releaseMs, 0.0f, 2000.0f, "%.0f ms" );
			}
			if( o.mode == Mode::Pulse )
			{
				ImGui::SetNextItemWidth( 200.0f );
				changed |= ImGui::SliderFloat( "Retombée", &o.releaseMs, 20.0f, 2000.0f, "%.0f ms" );
			}
			if( o.mode != Mode::Step )
			{
				ImGui::SameLine();
				ImGui::SetNextItemWidth( 200.0f );
				changed |= ImGui::SliderFloat( "Courbe", &o.curve, 0.2f, 4.0f, "%.2f" );
				ImGui::SetItemTooltip( "< 1 : réagit plus tôt   > 1 : ne garde que les pics" );
			}
			if( o.mode != Mode::Follow )
			{
				ImGui::SetNextItemWidth( 200.0f );
				changed |= ImGui::SliderInt( "1 coup sur", &o.everyN, 1, 16 );
				if( o.mode == Mode::Step )
				{
					ImGui::SameLine();
					ImGui::SetNextItemWidth( 200.0f );
					changed |= ImGui::SliderInt( "Pas", &o.steps, 2, 16 );
				}
			}
			ImGui::TextDisabled( o.source == Source::Intensity ? "Niveau par palier :" : "Intensité par palier :" );
			if( o.source == Source::Intensity )
				ImGui::SetItemTooltip( "La valeur envoyée dans chaque palier." );
			for( int sc = 0; sc < SCENE_COUNT; ++sc )
			{
				ImGui::SameLine();
				ImGui::SetNextItemWidth( 140.0f );
				ImGui::PushStyleColor( ImGuiCol_SliderGrab, SCENE_COLORS[ sc ] );
				changed |= ImGui::SliderFloat( SceneName( (Scene)sc ), &o.scene[ sc ], 0.0f, 1.0f, "%.2f" );
				ImGui::PopStyleColor();
			}

			// Sparkline of what this output sent.
			if( i < MAX_PLOTTED_OUTPUTS && ImPlot::BeginPlot( "##spark", ImVec2( -1.0f, 70.0f ),
			                                                ImPlotFlags_CanvasOnly | ImPlotFlags_NoInputs ) )
			{
				ImPlot::SetupAxes( nullptr, nullptr, ImPlotAxisFlags_NoDecorations | ImPlotAxisFlags_Lock,
				                   ImPlotAxisFlags_NoDecorations | ImPlotAxisFlags_Lock );
				ImPlot::SetupAxisLimits( ImAxis_X1, -timelineSeconds, 0.0, ImPlotCond_Always );
				ImPlot::SetupAxisLimits( ImAxis_Y1, -0.05, 1.05, ImPlotCond_Always );
				std::vector< float > xs, ys;
				for( const HistoryFrame& f : s.history )
				{
					xs.push_back( (float)( f.time - s.time ) );
					ys.push_back( f.output[ i ] );
				}
				ImPlot::PlotShaded( "##v", xs.data(), ys.data(), (int)xs.size(), 0.0 );
				ImPlot::PlotLine( "##l", xs.data(), ys.data(), (int)xs.size() );
				ImPlot::EndPlot();
			}
			ImGui::TreePop();
		}
		ImGui::PopID();
	}
	if( removeIndex >= 0 )
	{
		config.outputs.erase( config.outputs.begin() + removeIndex );
		MarkChanged();
	}
	if( ImGui::Button( "+ Ajouter une sortie" ) )
	{
		config.outputs.push_back( Output() );
		MarkChanged();
	}
}

void EditorUi::DrawSettings( const Snapshot& s )
{
	ImGui::SeparatorText( "OSC" );
	ImGui::SetNextItemWidth( 200.0f );
	changed |= ImGui::InputText( "Hôte", &config.host );
	ImGui::SameLine();
	ImGui::SetNextItemWidth( 120.0f );
	changed |= ImGui::InputInt( "Port", &config.port, 0 );
	ImGui::TextDisabled( "Arena : Préférences > OSC > activer « OSC Input » sur ce port (7000 par défaut)." );

	ImGui::SeparatorText( "Tempo" );
	ImGui::SetNextItemWidth( 300.0f );
	changed |= ImGui::DragFloatRange2( "Plage BPM", &config.minBpm, &config.maxBpm, 0.5f, 60.0f, 200.0f, "%.0f", "%.0f" );
	ImGui::SetItemTooltip( "Le BPM est cherché dans cette plage : évite de confondre avec la moitié ou le double." );
	ImGui::SetNextItemWidth( 300.0f );
	changed |= ImGui::SliderFloat( "Anticipation", &config.anticipationMs, 0.0f, 200.0f, "%.0f ms" );
	ImGui::SetItemTooltip( "Déclenche les temps en avance pour compenser la latence audio + vidéo." );
	changed |= ImGui::Checkbox( "Envoyer le tempo détecté à Resolume", &config.sendTempo );
	ImGui::SetNextItemWidth( 420.0f );
	changed |= ImGui::InputText( "Adresse tempo", &config.tempoAddress );
	ImGui::SetNextItemWidth( 420.0f );
	changed |= ImGui::InputText( "Adresse resync", &config.resyncAddress );

	ImGui::SeparatorText( "Paliers" );
	ImGui::SetNextItemWidth( 300.0f );
	changed |= ImGui::SliderFloat( "Calme forcé", &config.breakdownBeats, 2.0f, 32.0f, "%.0f temps" );
	for( int sc = 0; sc < SCENE_COUNT; ++sc )
	{
		ImGui::PushID( sc );
		ImGui::SetNextItemWidth( 420.0f );
		char label[ 64 ];
		std::snprintf( label, sizeof( label ), "OSC au début de « %s »", SceneName( (Scene)sc ) );
		changed |= ImGui::InputText( label, &config.sceneAddress[ sc ] );
		ImGui::PopID();
	}
	ImGui::TextDisabled( "Ex. /composition/columns/3/connect pour lancer une colonne." );

	ImGui::SeparatorText( "Détection" );
	ImGui::SetNextItemWidth( 300.0f );
	changed |= ImGui::SliderFloat( "Seuil de silence", &config.gateDb, -140.0f, 0.0f, "%.0f dB" );
	ImGui::SetNextItemWidth( 300.0f );
	changed |= ImGui::SliderFloat( "Plage dynamique", &config.dynamicDb, 6.0f, 60.0f, "%.0f dB" );
	ImGui::SetItemTooltip( "Écart sous le pic récent de chaque bande qui va de 0 à 1." );
	ImGui::SetNextItemWidth( 300.0f );
	changed |= ImGui::SliderFloat( "Flashes max", &config.maxFlashPerSec, 1.0f, 20.0f, "%.0f par seconde" );

	if( !s.recordingPath.empty() )
	{
		ImGui::SeparatorText( "Enregistrement" );
		ImGui::TextWrapped( "%s", s.recordingPath.c_str() );
	}
}

static std::string Clock( double seconds )
{
	char text[ 32 ];
	const int whole = std::max( 0, (int)seconds );
	std::snprintf( text, sizeof( text ), "%d:%02d.%d", whole / 60, whole % 60, (int)( ( seconds - whole ) * 10.0 ) % 10 );
	return text;
}

// Live / replay switch; in replay: pick a recording, analyse it, play it and move around in
// it from the overview of the whole recording.
void EditorUi::DrawReplayBar()
{
	if( ImGui::RadioButton( "Direct", !replayMode ) && replayMode )
	{
		replayMode = false;
		replay.Pause();
	}
	ImGui::SameLine();
	if( ImGui::RadioButton( "Replay", replayMode ) && !replayMode )
	{
		replayMode = true;
		recordings = ReplaySession::ListRecordings();
	}
	if( !replayMode )
	{
		ImGui::Separator();
		return;
	}

	// Recording to study.
	ImGui::SameLine( 0.0f, 24.0f );
	auto name = [ & ]( int i ) {
		return i < (int)recordings.size() ? std::filesystem::u8path( recordings[ i ] ).filename().u8string() : std::string( "(aucun)" );
	};
	ImGui::SetNextItemWidth( 320.0f );
	if( ImGui::BeginCombo( "##recording", name( recordingIndex ).c_str() ) )
	{
		recordings = ReplaySession::ListRecordings();
		for( int i = 0; i < (int)recordings.size(); ++i )
			if( ImGui::Selectable( name( i ).c_str(), i == recordingIndex ) )
				recordingIndex = i;
		ImGui::EndCombo();
	}
	ImGui::SameLine();
	if( replay.Busy() )
	{
		ImGui::ProgressBar( replay.Progress(), ImVec2( 200.0f, 0.0f ), "Analyse..." );
		ImGui::Separator();
		return;
	}
	if( ImGui::Button( "Analyser" ) && recordingIndex < (int)recordings.size() )
	{
		replay.Load( recordings[ recordingIndex ], config );
		overviewX.clear();
	}
	ImGui::SetItemTooltip( "Rejoue tout l'enregistrement dans l'analyse, avec les réglages actuels.\nÀ relancer après un changement de réglage." );
	if( !replay.Error().empty() )
	{
		ImGui::SameLine();
		ImGui::TextColored( ImVec4( 1.0f, 0.3f, 0.3f, 1.0f ), "%s", replay.Error().c_str() );
	}
	if( !replay.Ready() )
	{
		ImGui::Separator();
		return;
	}

	// Transport. Keys: space = play / pause, arrows = 2 s back / forward.
	const double duration = replay.Duration();
	double position       = replay.Position();
	ImGui::SameLine( 0.0f, 24.0f );
	const bool keys = !ImGui::GetIO().WantTextInput;
	if( ImGui::Button( replay.Playing() ? "Pause" : "Lecture", ImVec2( 80.0f, 0.0f ) ) || ( keys && ImGui::IsKeyPressed( ImGuiKey_Space, false ) ) )
		replay.Playing() ? replay.Pause() : replay.Play();
	ImGui::SameLine();
	if( ImGui::Button( "-5 s" ) || ( keys && ImGui::IsKeyPressed( ImGuiKey_LeftArrow ) ) )
		replay.Seek( position - ( ImGui::IsKeyPressed( ImGuiKey_LeftArrow ) ? 2.0 : 5.0 ) );
	ImGui::SameLine();
	if( ImGui::Button( "+5 s" ) || ( keys && ImGui::IsKeyPressed( ImGuiKey_RightArrow ) ) )
		replay.Seek( position + ( ImGui::IsKeyPressed( ImGuiKey_RightArrow ) ? 2.0 : 5.0 ) );
	ImGui::SameLine();
	static const float speeds[]      = { 0.25f, 0.5f, 1.0f, 2.0f, 4.0f };
	static const char* speedNames[] = { "x0.25", "x0.5", "x1", "x2", "x4" };
	int speedIndex                  = 2;
	for( int i = 0; i < 5; ++i )
		if( replay.Speed() == speeds[ i ] )
			speedIndex = i;
	ImGui::SetNextItemWidth( 80.0f );
	if( ImGui::Combo( "##speed", &speedIndex, speedNames, 5 ) )
		replay.SetSpeed( speeds[ speedIndex ] );
	ImGui::SetItemTooltip( "Le son n'est joué qu'à x1, et seulement pour un enregistrement .wav." );
	ImGui::SameLine();
	position = replay.Position();
	ImGui::Text( "%s / %s", Clock( position ).c_str(), Clock( duration ).c_str() );
	if( !replay.HasSound() )
	{
		ImGui::SameLine();
		ImGui::TextDisabled( "(spectres seuls : pas de son)" );
	}

	// Overview of the whole recording: energy, phases, play position. Click or drag to move.
	const std::vector< HistoryFrame >& all = replay.Overview();
	if( overviewX.size() != all.size() / 8 + 1 )
	{
		overviewX.clear();
		overviewY.clear();
		for( size_t i = 0; i < all.size(); i += 8 )
		{
			overviewX.push_back( (float)all[ i ].time );
			overviewY.push_back( all[ i ].band[ BAND_KICK ] );
		}
	}
	if( ImPlot::BeginPlot( "##overview", ImVec2( -1.0f, 90.0f ), ImPlotFlags_NoMenus | ImPlotFlags_NoBoxSelect | ImPlotFlags_NoLegend ) )
	{
		ImPlot::SetupAxes( nullptr, nullptr, ImPlotAxisFlags_Lock, ImPlotAxisFlags_Lock | ImPlotAxisFlags_NoTickLabels );
		ImPlot::SetupAxisLimits( ImAxis_X1, 0.0, duration, ImPlotCond_Always );
		ImPlot::SetupAxisLimits( ImAxis_Y1, 0.0, PHASE_TOP, ImPlotCond_Always );
		ImPlot::SetupAxisFormat( ImAxis_X1, []( double value, char* buffer, int size, void* ) {
			const int whole = (int)value;
			return std::snprintf( buffer, size, "%d:%02d", whole / 60, whole % 60 );
		} );
		ImPlot::SetNextLineStyle( BAND_COLORS[ BAND_KICK ], 1.0f );
		ImPlot::PlotLine( "##kick", overviewX.data(), overviewY.data(), (int)overviewX.size() );
		DrawPhaseStrip( all, 0.0 );
		if( ImPlot::IsPlotHovered() && ImGui::IsMouseClicked( ImGuiMouseButton_Left ) )
			replay.Seek( ImPlot::GetPlotMousePos().x );
		double head = position;
		if( ImPlot::DragLineX( 10, &head, ImVec4( 1.0f, 1.0f, 1.0f, 0.9f ), 2.0f ) )
			replay.Seek( head );
		ImPlot::EndPlot();
	}
	ImGui::Separator();
}

}//End namespace audiolink
