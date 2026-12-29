#include "SliceSelection.h"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <pugixml.hpp>
#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#endif

namespace fs = std::filesystem;

namespace
{
fs::path DocumentsDir()
{
#ifdef _WIN32
	// Documents may be redirected to another drive: ask the shell rather than guessing.
	fs::path documents;
	PWSTR path = nullptr;
	if( SUCCEEDED( SHGetKnownFolderPath( FOLDERID_Documents, 0, nullptr, &path ) ) )
		documents = path;
	CoTaskMemFree( path );
	return documents;
#else
	const char* home = std::getenv( "HOME" );
	return home ? fs::path( home ) / "Documents" : fs::path();
#endif
}

std::vector< SliceRef > ReadSlices( pugi::xml_node owner )
{
	std::vector< SliceRef > slices;
	for( pugi::xml_node node : owner.children( "Slice" ) )
		slices.push_back( { node.attribute( "screen" ).as_string(), node.attribute( "screenId" ).as_string(),
		                    node.attribute( "name" ).as_string(), node.attribute( "id" ).as_string() } );
	return slices;
}

// Index of the screen or slice meant by a name and an id, or -1. See SliceRef.
template< typename Item >
int Find( const std::vector< Item >& items, const std::string& name, const std::string& id )
{
	int named = -1, identified = -1;
	for( size_t i = 0; i < items.size(); ++i )
	{
		bool sameId = !id.empty() && items[ i ].id == id;
		if( items[ i ].name == name )
		{
			if( sameId )
				return (int)i;
			if( named < 0 )
				named = (int)i;
		}
		if( sameId && identified < 0 )
			identified = (int)i;
	}
	return named >= 0 ? named : identified;
}

}//End anonymous namespace

bool SliceRef::operator==( const SliceRef& other ) const
{
	return screen == other.screen && screenId == other.screenId && name == other.name && id == other.id;
}

bool SliceGroup::operator==( const SliceGroup& other ) const
{
	return name == other.name && slices == other.slices;
}

bool SliceSelection::operator==( const SliceSelection& other ) const
{
	return id == other.id && name == other.name && output == other.output && path == other.path && slices == other.slices && groups == other.groups;
}

std::string SelectionsPath()
{
	return ( DocumentsDir() / "Tahua" / "Slices" / "selections.xml" ).u8string();
}

bool ReadSelections( const std::string& utf8Path, std::vector< SliceSelection >& selections, std::string& error )
{
	std::ifstream file( fs::u8path( utf8Path ), std::ios::binary );
	if( !file )
	{
		error = "cannot open " + utf8Path;
		return false;
	}
	std::stringstream content;
	content << file.rdbuf();
	std::string text = content.str();
	pugi::xml_document doc;
	pugi::xml_parse_result parsed = doc.load_buffer( text.data(), text.size() );
	pugi::xml_node root           = doc.child( "TahuaSlices" );
	if( !parsed || !root )
	{
		error = "not a selections file: " + utf8Path;
		return false;
	}

	selections.clear();
	for( pugi::xml_node node : root.children( "Selection" ) )
	{
		SliceSelection selection;
		selection.id     = node.attribute( "id" ).as_string();
		selection.name   = node.attribute( "name" ).as_string();
		selection.output = node.attribute( "output" ).as_string();
		selection.path   = node.attribute( "path" ).as_string();
		selection.slices = ReadSlices( node );
		for( pugi::xml_node group : node.children( "Group" ) )
			selection.groups.push_back( { group.attribute( "name" ).as_string(), ReadSlices( group ) } );
		if( !selection.id.empty() )
			selections.push_back( std::move( selection ) );
	}
	return true;
}

bool IsFor( const SliceSelection& selection, const std::string& outputPath )
{
	return fs::u8path( outputPath ).filename() == fs::u8path( selection.output );
}

std::string FindOutput( const SliceSelection& selection, const std::string& slicesFile )
{
	std::error_code error;
	if( IsFor( selection, slicesFile ) && fs::is_regular_file( fs::u8path( slicesFile ), error ) )
		return slicesFile;
	if( !selection.path.empty() && fs::is_regular_file( fs::u8path( selection.path ), error ) )
		return selection.path;
	for( const char* product : { "Resolume Arena", "Resolume Avenue" } )
	{
		fs::path path = DocumentsDir() / product / "Presets" / "Advanced Output" / fs::u8path( selection.output );
		if( !selection.output.empty() && fs::is_regular_file( path, error ) )
			return path.u8string();
	}
	return slicesFile;
}

Preset ApplySelection( const Preset& output, const SliceSelection& selection )
{
	// What each slice of the output becomes: nothing, itself, or part of a group.
	const int NOTHING = -2, ITSELF = -1;
	std::vector< std::vector< int > > uses;
	for( const PresetScreen& screen : output.screens )
		uses.push_back( std::vector< int >( screen.slices.size(), NOTHING ) );
	auto use = [ & ]( const std::vector< SliceRef >& slices, int as ) {
		for( const SliceRef& ref : slices )
		{
			int screen = Find( output.screens, ref.screen, ref.screenId );
			int slice  = screen >= 0 ? Find( output.screens[ screen ].slices, ref.name, ref.id ) : -1;
			if( slice >= 0 )
				uses[ screen ][ slice ] = as;
		}
	};
	use( selection.slices, ITSELF );
	for( size_t g = 0; g < selection.groups.size(); ++g )
		use( selection.groups[ g ].slices, (int)g );

	std::vector< std::vector< const PresetSlice* > > members( selection.groups.size() );
	for( size_t s = 0; s < uses.size(); ++s )
		for( size_t i = 0; i < uses[ s ].size(); ++i )
			if( uses[ s ][ i ] >= 0 )
				members[ uses[ s ][ i ] ].push_back( &output.screens[ s ].slices[ i ] );
	std::vector< PresetSlice > merged;
	for( size_t g = 0; g < members.size(); ++g )
		merged.push_back( MergeSlices( output, members[ g ], selection.groups[ g ].name, (unsigned int)g ) );

	Preset result;
	result.width  = output.width;
	result.height = output.height;
	std::vector< bool > shown( merged.size(), false );
	for( size_t s = 0; s < uses.size(); ++s )
	{
		const PresetScreen& from = output.screens[ s ];
		PresetScreen screen;
		screen.name   = from.name;
		screen.id     = from.id;
		screen.aspect = from.aspect;
		std::vector< int > pieces( merged.size(), -1 );// where each group is in screen.slices
		for( size_t i = 0; i < uses[ s ].size(); ++i )
		{
			int as = uses[ s ][ i ];
			if( as == ITSELF )
				screen.slices.push_back( from.slices[ i ] );
			if( as < 0 || merged[ as ].samples.empty() )
				continue;
			if( pieces[ as ] < 0 )
			{
				pieces[ as ] = (int)screen.slices.size();
				screen.slices.push_back( merged[ as ] );
				// The shape in the composition is whole on the first screen, and only there. The
				// samples are on all of them, so that the pieces light up together.
				if( shown[ as ] )
				{
					screen.slices.back().triangles.clear();
					screen.slices.back().contours.clear();
				}
				shown[ as ] = true;
			}
			std::vector< float >& mesh = screen.slices[ pieces[ as ] ].mesh;
			mesh.insert( mesh.end(), from.slices[ i ].mesh.begin(), from.slices[ i ].mesh.end() );
		}
		screen.selected = !screen.slices.empty();
		result.screens.push_back( std::move( screen ) );
	}
	return result;
}
