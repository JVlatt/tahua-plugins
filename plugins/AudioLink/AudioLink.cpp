#include "AudioLink.h"
#include <cstdio>
#include "Editor.h"
using namespace ffglqs;

static PluginInstance pluginInstance = Effect::CreatePlugin< AudioLink >( tahua::MakePluginInfo() );

static const char fragmentShader[] = R"(
void main()
{
	fragColor = texture( inputTexture, i_uv );
}
)";

static constexpr int PRESET_SLOTS = 8;

AudioLink::AudioLink()
{
	SetFragmentShader( fragmentShader );

	std::vector< ParamOption::Option > slots;
	for( int i = 1; i <= PRESET_SLOTS; ++i )
		slots.push_back( { std::to_string( i ), (float)i } );

	// No FFGL FFT parameter: Arena 7.22 left it all zeros (2048 and 512 bins alike). The engine
	// captures the audio device itself.
	AddParam( editor = ParamTrigger::Create( "Editor" ) );
	AddParam( preset = ParamOption::Create( "Preset", slots ) );
	AddParam( sensitivity = ParamRange::Create( "Sensitivity", 0.5f, { 0.0f, 1.0f } ) );
	AddParam( intensity = ParamRange::Create( "Intensity", 1.0f, { 0.0f, 1.0f } ) );
	AddParam( autoScenes = ParamBool::Create( "AutoScenes", true ) );
	AddParam( forceDrop = ParamTrigger::Create( "ForceDrop" ) );
	AddParam( forceBreakdown = ParamTrigger::Create( "ForceBreak" ) );
	AddParam( tap = ParamTrigger::Create( "Tap" ) );
	AddParam( freeze = ParamBool::Create( "Freeze", false ) );
	AddParam( bypass = ParamBool::Create( "Bypass", false ) );
	AddParam( record = ParamBool::Create( "Record", false ) );
}

AudioLink::~AudioLink()
{
	// The editor window must not outlive the engine's plugin instance (nor the DLL).
	audiolink::DetachEditor( engine.get() );
}

void AudioLink::Update()
{
	const int slot = (int)preset->GetRealValue();
	if( slot != loadedSlot )
	{
		loadedSlot = slot;
		engine->LoadPreset( slot );
	}
	if( editor->GetValue() > 0.5f )
		audiolink::ShowEditor( engine );
	if( forceDrop->GetValue() > 0.5f )
		engine->ForceDrop();
	if( forceBreakdown->GetValue() > 0.5f )
		engine->ForceBreakdown();
	if( tap->GetValue() > 0.5f )
		engine->Tap();
	const bool recording = record->GetValue() > 0.5f;
	if( recording != wasRecording )
	{
		wasRecording = recording;
		engine->SetRecording( recording );
	}

	audiolink::Macros macros;
	macros.sensitivity = sensitivity->GetValue();
	macros.intensity   = intensity->GetValue();
	macros.autoScenes  = autoScenes->GetValue() > 0.5f;
	macros.freeze      = freeze->GetValue() > 0.5f;
	macros.bypass      = bypass->GetValue() > 0.5f;

	engine->ProcessCapture( macros );

	// One line in Resolume's log every 5 s: what the plugin really receives.
	const double time = audiolink::Now();
	if( time - lastLog >= 5.0 )
	{
		lastLog                         = time;
		const audiolink::Diagnostics d = engine->GetDiagnostics();
		char line[ 300 ];
		std::snprintf( line, sizeof( line ), "Tahua AudioLink: %.0f frames/s, %.0f spectra/s, max %.5f, %d Hz, %s", d.renderRate,
		               d.audioRate, d.fftMax, d.sampleRate, d.status.c_str() );
		FFGLLog::LogToHost( line );
	}
}
