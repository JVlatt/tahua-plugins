#pragma once
#include <string>
#include <vector>
#include "SliceLoader.h"

// The selection presets made in Tahua Launcher's editor, shared by every plugin:
// <Documents>/Tahua/Slices/selections.xml.
//
// <TahuaSlices version="1">
//   <Selection id="..." name="Wings" output="show.xml" path="E:\...\show.xml">
//     <Slice screen="L1" screenId="1676" name="WING_1" id="1677"/>
//     <Group name="Left"> <Slice .../> ... </Group>
//   </Selection>
// </TahuaSlices>

// Found by name first, so that it survives an output converted again, whose ids change; the ids
// tell apart slices of the same name, and find those that were renamed.
struct SliceRef
{
	std::string screen, screenId, name, id;
	bool operator==( const SliceRef& other ) const;
};

// Slices that count as a single one.
struct SliceGroup
{
	std::string name;
	std::vector< SliceRef > slices;
	bool operator==( const SliceGroup& other ) const;
};

struct SliceSelection
{
	std::string id, name;
	std::string output, path;// file name of its Advanced Output preset, and where it was
	std::vector< SliceRef > slices;
	std::vector< SliceGroup > groups;
	bool operator==( const SliceSelection& other ) const;
};

std::string SelectionsPath();
// Returns false and fills error if the file cannot be read.
bool ReadSelections( const std::string& utf8Path, std::vector< SliceSelection >& selections, std::string& error );

// Whether a selection was made for this Advanced Output preset, which may have moved: same file name.
bool IsFor( const SliceSelection& selection, const std::string& outputPath );
// The Advanced Output preset of a selection: slicesFile if it is that one, or where it was made or, on another
// machine, the same file name in Resolume's own folder, or else slicesFile.
std::string FindOutput( const SliceSelection& selection, const std::string& slicesFile );

// Keeps every screen of the output, with only the selected slices; each group is merged into one slice.
Preset ApplySelection( const Preset& output, const SliceSelection& selection );
