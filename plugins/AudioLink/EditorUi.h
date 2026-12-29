#pragma once
#include "Engine.h"
#include "ReplaySession.h"
#include <cstdlib>

namespace audiolink
{
// The editor's Dear ImGui content, independent of the window / graphics backend.
class EditorUi
{
public:
	// Draws one frame into the current ImGui context.
	void Draw( Engine& engine );
	bool alwaysOnTop = false;

private:
	void DrawHeader( Engine& engine, const Snapshot& s, bool replaying );
	void DrawReplayBar();
	void DrawSpectrum( const Snapshot& s );
	void DrawTimeline( const Snapshot& s );
	void DrawPhaseStrip( const std::vector< HistoryFrame >& frames, double origin );
	void DrawOutputs( Engine& engine, const Snapshot& s );
	void DrawSettings( const Snapshot& s );
	void MarkChanged();

	const Engine* engineShown = nullptr;
	Config config;
	int slot          = -1;
	bool changed      = false;
	bool dirty        = false;
	double dirtySince = 0.0;
	int editedBand    = 1;// BandId whose edges can be dragged on the spectrum
	float timelineSeconds = 10.0f;
	float spectrumTopDb   = 0.0f;
	bool showBand[ BAND_COUNT ] = { true, true, true, false, false };
	std::vector< AudioDevice > devices;

	bool replayMode = false;
	ReplaySession replay;
	std::vector< std::string > recordings;
	int recordingIndex = 0;
	std::vector< float > overviewX, overviewY;// cached curve of the whole recording
	const char* replayRequest = getenv( "AL_REPLAY" );
	double replaySeek         = -1.0;
	bool devicesListed = false;
};

}//End namespace audiolink
