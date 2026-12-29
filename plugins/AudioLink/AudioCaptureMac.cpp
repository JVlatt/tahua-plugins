// Audio capture on macOS is not written yet (CoreAudio). The plugin loads, but hears nothing.
#include "AudioCapture.h"

namespace audiolink
{
struct AudioCapture::Impl
{
};

AudioCapture::AudioCapture() :
	impl( std::make_unique< Impl >() )
{
}
AudioCapture::~AudioCapture() = default;

std::vector< AudioDevice > AudioCapture::List()
{
	return {};
}
void AudioCapture::Start( const AudioDevice& )
{
}
void AudioCapture::Stop()
{
}
void AudioCapture::Pull( std::vector< SpectrumFrame >& )
{
}
int AudioCapture::SampleRate() const
{
	return 0;
}
std::string AudioCapture::Status() const
{
	return "Capture audio pas encore disponible sur macOS";
}

}//End namespace audiolink
