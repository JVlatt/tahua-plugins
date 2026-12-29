// AudioLinkEditorDemo [bpm] [seconds]   the editor fed by the synthetic psytrance loop
// AudioLinkEditorDemo --live [seconds]  the editor fed by the real audio device (picked in Réglages)
// Opens the editor window without Resolume. OSC goes to the preset's target, like in the plugin.
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include "Editor.h"
#include "Synth.h"

using namespace audiolink;

int main( int argc, char** argv )
{
	const bool live = argc > 1 && std::string( argv[ 1 ] ) == "--live";
	Synth synth;
	if( argc > 1 && !live )
		synth.bpm = (float)std::atof( argv[ 1 ] );
	const double duration = argc > 2 ? std::atof( argv[ 2 ] ) : 600.0;

	auto engine = std::make_shared< Engine >();
	engine->LoadPreset( 1 );
	ShowEditor( engine );

	const double start = Now();
	SpectrumBuilder builder;
	std::vector< float > block;
	long long rendered = 0;// synthetic samples produced so far, kept in step with the clock
	while( Now() - start < duration )
	{
		if( live )
			engine->ProcessCapture( Macros() );
		else
		{
			const double now     = Now();
			const long long upTo = (long long)( ( now - start ) * synth.sampleRate );
			block.clear();
			synth.Render( rendered, (int)( upTo - rendered ), block );
			rendered = upTo;
			std::vector< SpectrumFrame > frames;
			builder.Push( block.data(), (int)block.size(), now, (int)synth.sampleRate, frames );
			engine->Process( now, frames, (int)synth.sampleRate, Macros() );
		}
		std::this_thread::sleep_for( std::chrono::milliseconds( 16 ) );
	}
	DetachEditor( engine.get() );
	return 0;
}
