#include "SliceEffect.h"
#include <algorithm>
#include <cctype>
#include <locale>
#include <sstream>
using namespace ffglqs;

namespace
{
// The quickstart has text parameters but no file parameter: same storage, other type.
class ParamFile : public ParamText
{
public:
	ParamFile( std::string name ) :
		ParamText( std::move( name ) )
	{
		type = FF_TYPE_FILE;
	}
};

const char SEPARATOR = '|';

// A family on one screen only.
std::string ScreenFamily( const std::string& screen, const std::string& family )
{
	return screen + '>' + family;
}

std::set< std::string > Split( const std::string& text )
{
	std::set< std::string > names;
	std::stringstream stream( text );
	std::string name;
	while( std::getline( stream, name, SEPARATOR ) )
	{
		if( !name.empty() )
			names.insert( name );
	}
	return names;
}

// Saved offsets: "screen>family=offset|...", in the C++ classic locale so that a host running
// in French does not turn 0.5 into 0,5.
std::map< std::string, float > ParseOffsets( const std::string& text )
{
	std::map< std::string, float > offsets;
	for( const std::string& entry : Split( text ) )
	{
		size_t equals = entry.rfind( '=' );
		if( equals == std::string::npos || equals == 0 )
			continue;
		std::istringstream value( entry.substr( equals + 1 ) );
		value.imbue( std::locale::classic() );
		float offset;
		if( value >> offset )
			offsets[ entry.substr( 0, equals ) ] = offset;
	}
	return offsets;
}

std::string JoinOffsets( const std::map< std::string, float >& offsets )
{
	std::ostringstream text;
	text.imbue( std::locale::classic() );
	for( const auto& entry : offsets )
	{
		if( text.tellp() > 0 )
			text << SEPARATOR;
		text << entry.first << '=' << entry.second;
	}
	return text.str();
}

// Whether text contains part, ignoring case and the spaces around part.
bool Contains( const std::string& text, const std::string& part )
{
	auto lower = []( std::string s ) {
		std::transform( s.begin(), s.end(), s.begin(), []( unsigned char c ) { return (char)std::tolower( c ); } );
		return s;
	};
	size_t first = part.find_first_not_of( ' ' ), last = part.find_last_not_of( ' ' );
	if( first == std::string::npos )
		return true;
	return lower( text ).find( lower( part.substr( first, last - first + 1 ) ) ) != std::string::npos;
}

void Log( const std::string& message )
{
	FFGLLog::LogToHost( ( std::string( TAHUA_PLUGIN_NAME ) + ": " + message ).c_str() );
}

std::filesystem::file_time_type FileTime( const std::string& utf8Path )
{
	std::error_code error;
	auto time = std::filesystem::last_write_time( std::filesystem::u8path( utf8Path ), error );
	return error ? std::filesystem::file_time_type::min() : time;
}

}//End anonymous namespace

void SliceEffect::AddSliceParams()
{
	slicesFile = std::make_shared< ParamFile >( "Slices" );
	SetFileParamInfo( (unsigned int)params.size(), "Slices", { "xml" }, "" );
	params.push_back( slicesFile );

	// Names become shader uniforms, hence no spaces.
	selectionIndex   = AddListOption( "SlicePreset", "Slice Preset", MAX_SELECTIONS );
	selectionIdIndex = (unsigned int)params.size();
	selectionId      = ParamText::create( "SlicePresetId" );
	AddParam( selectionId );
	SetParamVisibility( selectionIdIndex, false, false );
}

void SliceEffect::AddFamilyOffsetParams()
{
	// Hidden: the sliders below are the UI.
	familyOffsetsIndex = (unsigned int)params.size();
	familyOffsetsText  = ParamText::create( "FamilyOffsets" );
	AddParam( familyOffsetsText );
	SetParamVisibility( familyOffsetsIndex, false, false );

	familyScreenIndex = AddScreenOption( "FamilyScreen", "Screen" );
	SetParamGroup( familyScreenIndex, "Slices" );
	// Only the families whose name contains this text are shown, whatever the case.
	unsigned int searchIndex = (unsigned int)params.size();
	familySearch             = ParamText::create( "Search" );
	AddParam( familySearch );
	SetParamGroup( searchIndex, "Slices" );
	TrackParam( searchIndex );
	// FFGL parameters cannot be added after construction: a pool of sliders is declared up
	// front, then renamed and shown for the slice families of the picked screen.
	firstFamilySlider = (unsigned int)params.size();
	for( int i = 0; i < MAX_FAMILIES; ++i )
	{
		unsigned int index = (unsigned int)params.size();
		AddParam( ParamRange::Create( "Family" + std::to_string( i + 1 ) + "Offset", 0.0f, { -1.0f, 1.0f } ) );
		SetParamGroup( index, "Slices" );
		SetParamVisibility( index, false, false );
		TrackParam( index );
	}
}

void SliceEffect::TrackParam( unsigned int index )
{
	trackedParams.insert( index );
}

FFResult SliceEffect::SetFloatParameter( unsigned int index, float value )
{
	float before    = index < params.size() ? params[ index ]->GetValue() : 0.0f;
	FFResult result = Effect::SetFloatParameter( index, value );
	if( result == FF_SUCCESS && trackedParams.count( index ) != 0 && params[ index ]->GetValue() != before )
		++trackedChanges;
	return result;
}

FFResult SliceEffect::SetTextParameter( unsigned int index, const char* value )
{
	auto text          = index < params.size() ? std::dynamic_pointer_cast< ParamText >( params[ index ] ) : nullptr;
	std::string before = text ? text->text : std::string();
	FFResult result    = Effect::SetTextParameter( index, value );
	if( result == FF_SUCCESS && trackedParams.count( index ) != 0 && text->text != before )
		++trackedChanges;
	return result;
}

unsigned int SliceEffect::AddListOption( const std::string& name, const std::string& displayName, int size )
{
	unsigned int index = (unsigned int)params.size();
	std::vector< ParamOption::Option > entries;
	for( int i = 0; i < size; ++i )
		entries.push_back( { name + std::to_string( i + 1 ), (float)i } );
	AddParam( ParamOption::Create( name, entries ) );
	SetParamDisplayName( index, displayName, false );
	SetParamElements( index, { "-" }, { 0.0f }, false );
	TrackParam( index );
	return index;
}

void SliceEffect::ShowList( unsigned int index, const std::vector< std::string >& names, int choice )
{
	std::vector< float > values;
	for( size_t i = 0; i < names.size(); ++i )
		values.push_back( (float)i );
	SetParamElements( index, names, values, true );
	if( params[ index ]->GetValue() != (float)choice )
	{
		params[ index ]->SetValue( (float)choice );
		RaiseParamEvent( index, FF_EVENT_FLAG_VALUE );
	}
}

unsigned int SliceEffect::AddScreenOption( const std::string& name, const std::string& displayName )
{
	return AddListOption( name, displayName, MAX_SCREENS );
}

void SliceEffect::ShowScreenNames( unsigned int index )
{
	std::vector< std::string > names;
	for( size_t i = 0; i < preset.screens.size() && i < MAX_SCREENS; ++i )
		names.push_back( preset.screens[ i ].name );
	if( names.empty() )
		names.push_back( "-" );
	int choice = (int)params[ index ]->GetValue();
	ShowList( index, names, choice < (int)names.size() ? choice : 0 );
}

bool SliceEffect::PollSelections()
{
	auto now = std::chrono::steady_clock::now();
	if( now < nextPoll )
		return false;
	nextPoll         = now + std::chrono::milliseconds( 500 );
	std::string path = SelectionsPath();
	auto time        = FileTime( path );
	if( time == selectionsTime )
		return false;
	selectionsTime = time;
	std::string error;
	// Unreadable: what was read before is kept.
	if( !ReadSelections( path, selections, error ) )
	{
		Log( error );
		return false;
	}
	if( selections.size() > MAX_SELECTIONS - 2 )
		Log( "too many slice presets, the last ones are not listed" );
	return true;
}

const SliceSelection* SliceEffect::PickedSelection() const
{
	for( const SliceSelection& selection : selections )
		if( selection.id == pickedId )
			return &selection;
	return nullptr;
}

void SliceEffect::ShowSelections()
{
	std::vector< std::string > names{ "All Slices" };
	shownIds   = { "" };
	int choice = pickedId.empty() ? 0 : -1;
	// Those made for the Slices file; without one, all of them, with their file if there are several.
	const std::string& file = slicesFile->text;
	bool severalFiles       = std::any_of( selections.begin(), selections.end(), [ & ]( const SliceSelection& s ) { return s.output != selections.front().output; } );
	for( const SliceSelection& selection : selections )
	{
		bool fits = file.empty() || IsFor( selection, file );
		if( selection.id == pickedId )
			choice = (int)names.size();
		else if( !fits || names.size() >= MAX_SELECTIONS - 1 )
			continue;
		bool showFile = severalFiles && ( file.empty() || !fits );
		names.push_back( showFile ? selection.name + " (" + std::filesystem::u8path( selection.output ).stem().u8string() + ")" : selection.name );
		shownIds.push_back( selection.id );
	}
	// Deleted, or made on another machine.
	if( choice < 0 )
	{
		choice = (int)names.size();
		names.push_back( "(missing)" );
		shownIds.push_back( pickedId );
	}
	ShowList( selectionIndex, names, choice );
}

SliceEffect::SelectionUpdate SliceEffect::UpdateSelection()
{
	bool resynced  = trackedChanges > 1;
	trackedChanges = 0;

	// The host restores the saved id (composition load, undo): the list follows. Otherwise a
	// choice that is not the one shown was picked.
	bool restored = selectionId->text != pickedId;
	bool clicked  = false;
	int choice    = (int)params[ selectionIndex ]->GetValue();
	if( restored )
		pickedId = selectionId->text;
	else if( !resynced && choice < (int)shownIds.size() && shownIds[ choice ] != pickedId )
	{
		clicked = true;
		pickedId = selectionId->text = shownIds[ choice ];
		RaiseParamEvent( selectionIdIndex, FF_EVENT_FLAG_VALUE );
	}
	bool listed = PollSelections();
	bool fileChanged = slicesFile->text != readSlicesFile;
	// Another file picked by hand, not restored with the preset: a preset made for another one is dropped.
	if( fileChanged && applied && !restored && !clicked && !slicesFile->text.empty() )
	{
		const SliceSelection* picked = PickedSelection();
		if( picked && !IsFor( *picked, slicesFile->text ) )
		{
			pickedId = selectionId->text = "";
			RaiseParamEvent( selectionIdIndex, FF_EVENT_FLAG_VALUE );
		}
	}
	if( listed || restored || resynced || fileChanged || shownIds.empty() )
		ShowSelections();

	// Family sliders: like the list, but several at once, for the screen that was picked.
	bool offsetsRestored = familyOffsetsText && familyOffsetsText->text != JoinOffsets( familyOffsets );
	bool offsetsMoved    = false;
	bool familiesPicked  = familyOffsetsText && ( (int)params[ familyScreenIndex ]->GetValue() != familyScreenChoice || familySearch->text != shownSearch );
	if( offsetsRestored )
	{
		familyOffsets           = ParseOffsets( familyOffsetsText->text );
		familyOffsetsText->text = JoinOffsets( familyOffsets );
	}
	else if( familyOffsetsText && !resynced && !familiesPicked )
		offsetsMoved = ReadFamilyOffsets();

	SelectionUpdate update;
	update.resynced = resynced;
	if( !applied || listed || restored || clicked || fileChanged )
	{
		readSlicesFile                = slicesFile->text;
		const SliceSelection* picked = PickedSelection();
		std::string path              = picked ? FindOutput( *picked, readSlicesFile ) : pickedId.empty() ? readSlicesFile : std::string();
		// Saved presets are the moment to notice that the output they were made from changed too.
		update.presetLoaded = path != loadedPath || ( listed && !path.empty() && FileTime( path ) != loadedTime );
		if( update.presetLoaded )
		{
			loadedPath = path;
			loadedTime = FileTime( path );
			output     = Preset();
			std::string error;
			if( !path.empty() && !LoadPreset( path, output, error ) )
				Log( error );
		}
		SliceSelection selection = picked ? *picked : SliceSelection();
		if( !applied || update.presetLoaded || pickedId != appliedId || !( selection == appliedSelection ) )
		{
			if( !pickedId.empty() && !picked )
				Log( "the picked slice preset is not in " + SelectionsPath() );
			preset           = picked ? ApplySelection( output, selection ) : output;
			applied          = true;
			appliedId        = pickedId;
			appliedSelection = std::move( selection );
			update.changed   = true;
		}
	}
	if( familyOffsetsText )
	{
		if( update.presetLoaded )
			ShowScreenNames( familyScreenIndex );
		if( update.changed || offsetsRestored || familiesPicked || resynced )
			ShowFamilyOffsets();
		update.changed |= offsetsRestored || offsetsMoved;
	}
	return update;
}

void SliceEffect::ClearPreset()
{
	loadedPath.clear();
	output = preset = Preset();
	applied         = false;
}

float SliceEffect::FamilyOffset( const PresetScreen& screen, const PresetSlice& slice ) const
{
	return OffsetOf( screen.name, slice.family );
}

float SliceEffect::OffsetOf( const std::string& screen, const std::string& family ) const
{
	auto saved = familyOffsets.find( ScreenFamily( screen, family ) );
	return saved != familyOffsets.end() ? saved->second : 0.0f;
}

bool SliceEffect::ReadFamilyOffsets()
{
	bool changed = false;
	for( size_t i = 0; i < shownFamilies.size(); ++i )
	{
		float offset = params[ firstFamilySlider + i ]->GetValue();
		if( offset == OffsetOf( familyScreen, shownFamilies[ i ] ) )
			continue;
		if( offset == 0.0f )
			familyOffsets.erase( ScreenFamily( familyScreen, shownFamilies[ i ] ) );
		else
			familyOffsets[ ScreenFamily( familyScreen, shownFamilies[ i ] ) ] = offset;
		changed = true;
	}
	if( changed )
	{
		familyOffsetsText->text = JoinOffsets( familyOffsets );
		RaiseParamEvent( familyOffsetsIndex, FF_EVENT_FLAG_VALUE );
	}
	return changed;
}

void SliceEffect::ShowFamilyOffsets()
{
	familyScreenChoice = (int)params[ familyScreenIndex ]->GetValue();
	shownSearch        = familySearch->text;
	std::set< std::string > families;
	if( familyScreenChoice < (int)preset.screens.size() )
	{
		const PresetScreen& screen = preset.screens[ familyScreenChoice ];
		familyScreen               = screen.name;
		for( const PresetSlice& slice : screen.slices )
			if( Contains( slice.family, shownSearch ) )
				families.insert( slice.family );
	}
	shownFamilies.assign( families.begin(), families.end() );
	shownFamilies.resize( std::min( shownFamilies.size(), (size_t)MAX_FAMILIES ) );
	for( int i = 0; i < MAX_FAMILIES; ++i )
	{
		unsigned int index = firstFamilySlider + i;
		bool shown         = i < (int)shownFamilies.size();
		SetParamVisibility( index, shown, true );
		if( !shown )
			continue;
		SetParamDisplayName( index, shownFamilies[ i ] + " Z", true );
		float value = OffsetOf( familyScreen, shownFamilies[ i ] );
		if( params[ index ]->GetValue() != value )
		{
			params[ index ]->SetValue( value );
			RaiseParamEvent( index, FF_EVENT_FLAG_VALUE );
		}
	}
}
