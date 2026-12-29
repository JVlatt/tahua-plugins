// WASAPI shared-mode capture: works next to Resolume on the same device, and on output
// devices through loopback.
#include "AudioCapture.h"
#include <atomic>
#include <cmath>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <windows.h>
#include <initguid.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>

#pragma comment( lib, "ole32.lib" )

namespace audiolink
{
// KSDATAFORMAT_SUBTYPE_IEEE_FLOAT, without the kernel-streaming headers.
const GUID FLOAT_SUBFORMAT = { 0x00000003, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };

namespace
{
template< typename T >
void Release( T*& p )
{
	if( p )
		p->Release();
	p = nullptr;
}

std::string Utf8( const wchar_t* text )
{
	const int size = WideCharToMultiByte( CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr );
	std::string out( size > 0 ? size - 1 : 0, '\0' );
	if( size > 1 )
		WideCharToMultiByte( CP_UTF8, 0, text, -1, out.data(), size, nullptr, nullptr );
	return out;
}

std::string FriendlyName( IMMDevice* device )
{
	std::string name;
	IPropertyStore* store = nullptr;
	if( SUCCEEDED( device->OpenPropertyStore( STGM_READ, &store ) ) )
	{
		PROPVARIANT value;
		PropVariantInit( &value );
		if( SUCCEEDED( store->GetValue( PKEY_Device_FriendlyName, &value ) ) && value.vt == VT_LPWSTR )
			name = Utf8( value.pwszVal );
		PropVariantClear( &value );
	}
	Release( store );
	return name;
}

// Runs `work` on a fresh multithreaded-COM thread: the caller's thread may already be a
// single-threaded apartment (Resolume's UI or render thread).
template< typename Work >
void OnComThread( Work work )
{
	std::thread( [ & ] {
		const HRESULT init = CoInitializeEx( nullptr, COINIT_MULTITHREADED );
		work();
		if( SUCCEEDED( init ) )
			CoUninitialize();
	} ).join();
}

}//End anonymous namespace

struct AudioCapture::Impl
{
	std::thread thread;
	std::atomic< bool > stop{ false };
	mutable std::mutex mutex;// guards the fields below
	std::deque< SpectrumFrame > frames;
	std::string status = "Arrêtée";
	int sampleRate     = 0;

	void SetStatus( const std::string& text, int rate )
	{
		std::lock_guard< std::mutex > lock( mutex );
		status     = text;
		sampleRate = rate;
	}

	void Run( AudioDevice device );
	bool Capture( const AudioDevice& device );
};

// Opens the device and captures until stopped or the device disappears. False on failure.
bool AudioCapture::Impl::Capture( const AudioDevice& device )
{
	IMMDeviceEnumerator* enumerator = nullptr;
	IMMDevice* endpoint             = nullptr;
	IAudioClient* client            = nullptr;
	IAudioCaptureClient* capture    = nullptr;
	WAVEFORMATEX* format            = nullptr;
	const EDataFlow flow            = device.output ? eRender : eCapture;
	const std::string label         = device.name.empty() ? "entrée par défaut" : device.name;
	bool ok                         = false;

	auto fail = [ & ]( const char* what ) {
		SetStatus( label + " : " + what, 0 );
	};

	if( FAILED( CoCreateInstance( __uuidof( MMDeviceEnumerator ), nullptr, CLSCTX_ALL, IID_PPV_ARGS( &enumerator ) ) ) )
		fail( "audio Windows indisponible" );
	else
	{
		if( device.name.empty() )
			enumerator->GetDefaultAudioEndpoint( flow, eConsole, &endpoint );
		else
		{
			IMMDeviceCollection* devices = nullptr;
			UINT count                   = 0;
			if( SUCCEEDED( enumerator->EnumAudioEndpoints( flow, DEVICE_STATE_ACTIVE, &devices ) ) )
				devices->GetCount( &count );
			for( UINT i = 0; i < count && !endpoint; ++i )
			{
				IMMDevice* candidate = nullptr;
				if( SUCCEEDED( devices->Item( i, &candidate ) ) && FriendlyName( candidate ) == device.name )
					endpoint = candidate;
				else
					Release( candidate );
			}
			Release( devices );
		}
		if( !endpoint )
			fail( "périphérique introuvable (débranché ?)" );
	}

	if( endpoint && FAILED( endpoint->Activate( __uuidof( IAudioClient ), CLSCTX_ALL, nullptr, (void**)&client ) ) )
		fail( "impossible d'ouvrir le périphérique" );
	if( client && FAILED( client->GetMixFormat( &format ) ) )
		fail( "format audio inconnu" );

	// Sample format of the shared-mode mix: almost always 32-bit float.
	bool isFloat = false;
	if( format )
	{
		isFloat = format->wFormatTag == WAVE_FORMAT_IEEE_FLOAT;
		if( format->wFormatTag == WAVE_FORMAT_EXTENSIBLE )
			isFloat = ( (WAVEFORMATEXTENSIBLE*)format )->SubFormat == FLOAT_SUBFORMAT;
		if( !( isFloat && format->wBitsPerSample == 32 ) && format->wBitsPerSample != 16 && format->wBitsPerSample != 32 )
		{
			fail( "format d'échantillons non géré" );
			CoTaskMemFree( format );
			format = nullptr;
		}
	}

	if( format )
	{
		const DWORD flags = device.output ? AUDCLNT_STREAMFLAGS_LOOPBACK : 0;
		if( FAILED( client->Initialize( AUDCLNT_SHAREMODE_SHARED, flags, 1000000 /* 100 ms */, 0, format, nullptr ) ) ||
		    FAILED( client->GetService( IID_PPV_ARGS( &capture ) ) ) || FAILED( client->Start() ) )
			fail( "le périphérique refuse la capture" );
		else
		{
			ok                  = true;
			const int rate      = (int)format->nSamplesPerSec;
			const int channels  = format->nChannels;
			const int bits      = format->wBitsPerSample;
			SetStatus( label + ( device.output ? " (sortie)" : "" ) + " · " + std::to_string( rate ) + " Hz", rate );

			SpectrumBuilder builder;
			std::vector< float > mono;
			std::vector< SpectrumFrame > made;
			while( !stop )
			{
				Sleep( 4 );
				UINT32 packet = 0;
				HRESULT hr    = S_OK;
				while( !stop && SUCCEEDED( hr = capture->GetNextPacketSize( &packet ) ) && packet > 0 )
				{
					BYTE* data   = nullptr;
					UINT32 count = 0;
					DWORD state  = 0;
					UINT64 qpc   = 0;
					if( FAILED( hr = capture->GetBuffer( &data, &count, &state, nullptr, &qpc ) ) )
						break;
					mono.assign( count, 0.0f );
					if( !( state & AUDCLNT_BUFFERFLAGS_SILENT ) )
					{
						for( UINT32 f = 0; f < count; ++f )
						{
							float sum = 0.0f;
							for( int c = 0; c < channels; ++c )
							{
								const size_t index = (size_t)f * channels + c;
								if( isFloat )
									sum += ( (const float*)data )[ index ];
								else if( bits == 16 )
									sum += ( (const int16_t*)data )[ index ] / 32768.0f;
								else
									sum += ( (const int32_t*)data )[ index ] / 2147483648.0f;
							}
							mono[ f ] = sum / channels;
						}
					}
					capture->ReleaseBuffer( count );

					// The packet's QPC time (100 ns units) is on the same clock as Now().
					double last = qpc ? qpc * 1e-7 + ( count - 1.0 ) / rate : Now();
					if( std::abs( last - Now() ) > 1.0 )
						last = Now();
					builder.Push( mono.data(), (int)count, last, rate, made );
				}
				if( !made.empty() )
				{
					std::lock_guard< std::mutex > lock( mutex );
					for( SpectrumFrame& frame : made )
						frames.push_back( std::move( frame ) );
					while( frames.size() > 400 )// nobody pulls (plugin not rendered): keep 4 s
						frames.pop_front();
					made.clear();
				}
				if( FAILED( hr ) )
				{
					fail( "périphérique perdu, nouvel essai..." );
					break;
				}
			}
			client->Stop();
		}
	}

	if( format )
		CoTaskMemFree( format );
	Release( capture );
	Release( client );
	Release( endpoint );
	Release( enumerator );
	return ok;
}

void AudioCapture::Impl::Run( AudioDevice device )
{
	const HRESULT init = CoInitializeEx( nullptr, COINIT_MULTITHREADED );
	// Retry every 2 s: a USB sound card unplugged and plugged back comes back on its own.
	while( !stop )
	{
		Capture( device );
		for( int i = 0; i < 20 && !stop; ++i )
			Sleep( 100 );
	}
	if( SUCCEEDED( init ) )
		CoUninitialize();
}

AudioCapture::AudioCapture() :
	impl( std::make_unique< Impl >() )
{
}

AudioCapture::~AudioCapture()
{
	Stop();
}

void AudioCapture::Start( const AudioDevice& device )
{
	Stop();
	impl->stop = false;
	impl->SetStatus( "Ouverture...", 0 );
	impl->thread = std::thread( [ this, device ] { impl->Run( device ); } );
}

void AudioCapture::Stop()
{
	impl->stop = true;
	if( impl->thread.joinable() )
		impl->thread.join();
	std::lock_guard< std::mutex > lock( impl->mutex );
	impl->frames.clear();
}

void AudioCapture::Pull( std::vector< SpectrumFrame >& out )
{
	std::lock_guard< std::mutex > lock( impl->mutex );
	for( SpectrumFrame& frame : impl->frames )
		out.push_back( std::move( frame ) );
	impl->frames.clear();
}

int AudioCapture::SampleRate() const
{
	std::lock_guard< std::mutex > lock( impl->mutex );
	return impl->sampleRate;
}

std::string AudioCapture::Status() const
{
	std::lock_guard< std::mutex > lock( impl->mutex );
	return impl->status;
}

std::vector< AudioDevice > AudioCapture::List()
{
	std::vector< AudioDevice > list;
	OnComThread( [ & ] {
		IMMDeviceEnumerator* enumerator = nullptr;
		if( FAILED( CoCreateInstance( __uuidof( MMDeviceEnumerator ), nullptr, CLSCTX_ALL, IID_PPV_ARGS( &enumerator ) ) ) )
			return;
		for( EDataFlow flow : { eCapture, eRender } )
		{
			IMMDeviceCollection* devices = nullptr;
			UINT count                   = 0;
			if( SUCCEEDED( enumerator->EnumAudioEndpoints( flow, DEVICE_STATE_ACTIVE, &devices ) ) )
				devices->GetCount( &count );
			for( UINT i = 0; i < count; ++i )
			{
				IMMDevice* device = nullptr;
				if( SUCCEEDED( devices->Item( i, &device ) ) )
					list.push_back( { FriendlyName( device ), flow == eRender } );
				Release( device );
			}
			Release( devices );
		}
		Release( enumerator );
	} );
	return list;
}

}//End namespace audiolink
