// The macOS editor window is not written yet: the plugin still analyses the audio and sends
// OSC with the presets made on Windows, but the Editor button does nothing.
#include "Editor.h"

namespace audiolink
{
void ShowEditor( std::shared_ptr< Engine > )
{
}

void DetachEditor( const Engine* )
{
}

}//End namespace audiolink
