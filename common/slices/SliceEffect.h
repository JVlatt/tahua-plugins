#pragma once
#include <chrono>
#include <filesystem>
#include <map>
#include <set>
#include <TahuaPlugin.h>
#include "SliceLoader.h"
#include "SliceSelection.h"

// An effect that draws the slices of an Advanced Output preset: all of them, or those of a selection
// preset made in Tahua Launcher (see SliceSelection.h), picked in a list. Derived plugins call
// AddSliceParams() first.
class SliceEffect : public ffglqs::Effect
{
public:
	// Count the host's changes to the tracked parameters, for UpdateSelection().
	FFResult SetFloatParameter( unsigned int index, float value ) override;
	FFResult SetTextParameter( unsigned int index, const char* value ) override;

protected:
	static const int MAX_SCREENS    = 32;
	static const int MAX_FAMILIES   = 64;
	static const int MAX_SELECTIONS = 128;

	struct SelectionUpdate
	{
		bool presetLoaded = false;// a new file was read: the screens changed
		bool changed      = false;// the slices or their offsets changed (always true when presetLoaded)
		// The host changed several tracked parameters at once since the last frame. A person
		// changes one at a time: this is the host sending back values it held, which may be
		// stale (values the plugin changed itself that the host missed). They must not be taken
		// as clicks: the plugin shows its own state again instead.
		bool resynced = false;
	};
	// Parameters whose meaning the plugin changes, or that it sets itself (sliders shown for
	// other names, option lists reset after use...). The selection's own are tracked already.
	void TrackParam( unsigned int index );

	// The Advanced Output file and the selection preset.
	void AddSliceParams();
	// Sliders that set the offset of each slice family of the screen picked above them;
	// FamilyOffset() reads it.
	void AddFamilyOffsetParams();
	// Call from Update(): follows the parameters above and the selections file.
	SelectionUpdate UpdateSelection();
	// Call from Clean().
	void ClearPreset();

	float FamilyOffset( const PresetScreen& screen, const PresetSlice& slice ) const;

	// An option with MAX_SCREENS entries, so that the quickstart accepts any index the host
	// sends, shown as the screen names of the loaded preset by ShowScreenNames().
	unsigned int AddScreenOption( const std::string& name, const std::string& displayName );
	void ShowScreenNames( unsigned int index );

	// The slices to draw, with each group as one slice. Every screen of the file is there: those
	// without any selected slice are not selected.
	Preset preset;

private:
	unsigned int AddListOption( const std::string& name, const std::string& displayName, int size );
	void ShowList( unsigned int index, const std::vector< std::string >& names, int choice );
	// Reads the selections file again if it changed; returns whether it did.
	bool PollSelections();
	void ShowSelections();
	const SliceSelection* PickedSelection() const;
	// Updates offsets from the family sliders; returns whether any was moved.
	bool ReadFamilyOffsets();
	void ShowFamilyOffsets();
	float OffsetOf( const std::string& screen, const std::string& family ) const;

	std::shared_ptr< ffglqs::ParamText > slicesFile;
	unsigned int selectionIndex = 0;                   // the list
	unsigned int selectionIdIndex = 0;
	std::shared_ptr< ffglqs::ParamText > selectionId;// what is picked, saved by id: the list may change
	unsigned int familyScreenIndex = 0;
	std::shared_ptr< ffglqs::ParamText > familySearch;// filters the family sliders
	unsigned int firstFamilySlider = 0;
	std::shared_ptr< ffglqs::ParamText > familyOffsetsText;// null without AddFamilyOffsetParams()
	unsigned int familyOffsetsIndex = 0;

	std::vector< SliceSelection > selections;
	std::filesystem::file_time_type selectionsTime;// of the file, when read
	std::chrono::steady_clock::time_point nextPoll;
	std::vector< std::string > shownIds;// of each entry of the list; "" is every slice
	std::string pickedId;               // selectionId as last read or written

	Preset output;// the whole file
	std::string loadedPath, readSlicesFile;
	std::filesystem::file_time_type loadedTime;
	bool applied = false;          // preset is up to date with the two below
	std::string appliedId;
	SliceSelection appliedSelection;

	std::map< std::string, float > familyOffsets;// by "screen>family"; 0 when absent
	std::vector< std::string > shownFamilies;    // name shown by each visible slider
	std::string familyScreen;                    // whose families they are
	std::string shownSearch;                     // the search they match
	int familyScreenChoice = -1;
	std::set< unsigned int > trackedParams;
	int trackedChanges = 0;// by the host, since the last UpdateSelection()
};
