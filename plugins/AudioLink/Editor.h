#pragma once
#include <memory>
#include "Engine.h"

namespace audiolink
{
// One editor window per process (Dear ImGui keeps global state), running on its own thread.
// Showing it for another instance switches the engine it edits.
void ShowEditor( std::shared_ptr< Engine > engine );
// Closes the window, and joins its thread, if it is editing this engine.
void DetachEditor( const Engine* engine );

}//End namespace audiolink
