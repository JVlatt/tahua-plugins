// Editor window on Windows: Win32 + Direct3D 11, on a thread of its own, so it never touches
// Resolume's OpenGL context or blocks its render thread.
#include "Editor.h"
#include <atomic>
#include <mutex>
#include <thread>
#include <d3d11.h>
#include <imgui.h>
#include <implot.h>
#include <backends/imgui_impl_dx11.h>
#include <backends/imgui_impl_win32.h>
#include "EditorUi.h"

#pragma comment( lib, "d3d11.lib" )

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler( HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam );

namespace audiolink
{
namespace
{
constexpr UINT WM_APP_RAISE = WM_APP + 1;

std::mutex mutex;// guards the globals below
std::thread thread;
std::shared_ptr< Engine > engine;
std::atomic< HWND > window{ nullptr };
std::atomic< bool > alive{ false };
std::atomic< bool > quit{ false };

ID3D11Device* device               = nullptr;
ID3D11DeviceContext* context       = nullptr;
IDXGISwapChain* swapChain          = nullptr;
ID3D11RenderTargetView* renderView = nullptr;
UINT resizeWidth = 0, resizeHeight = 0;

void CreateRenderTarget()
{
	ID3D11Texture2D* backBuffer = nullptr;
	swapChain->GetBuffer( 0, IID_PPV_ARGS( &backBuffer ) );
	device->CreateRenderTargetView( backBuffer, nullptr, &renderView );
	backBuffer->Release();
}

void ReleaseRenderTarget()
{
	if( renderView )
		renderView->Release();
	renderView = nullptr;
}

bool CreateDevice( HWND hwnd )
{
	DXGI_SWAP_CHAIN_DESC sd                = {};
	sd.BufferCount                         = 2;
	sd.BufferDesc.Format                   = DXGI_FORMAT_R8G8B8A8_UNORM;
	sd.BufferDesc.RefreshRate.Numerator    = 60;
	sd.BufferDesc.RefreshRate.Denominator  = 1;
	sd.Flags                               = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
	sd.BufferUsage                         = DXGI_USAGE_RENDER_TARGET_OUTPUT;
	sd.OutputWindow                        = hwnd;
	sd.SampleDesc.Count                    = 1;
	sd.Windowed                            = TRUE;
	sd.SwapEffect                          = DXGI_SWAP_EFFECT_DISCARD;
	const D3D_FEATURE_LEVEL levels[]       = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
	D3D_FEATURE_LEVEL level;
	HRESULT hr = D3D11CreateDeviceAndSwapChain( nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2, D3D11_SDK_VERSION,
	                                            &sd, &swapChain, &device, &level, &context );
	if( hr == DXGI_ERROR_UNSUPPORTED )// no GPU driver: software rasterizer
		hr = D3D11CreateDeviceAndSwapChain( nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels, 2, D3D11_SDK_VERSION,
		                                    &sd, &swapChain, &device, &level, &context );
	if( FAILED( hr ) )
		return false;
	CreateRenderTarget();
	return true;
}

void ReleaseDevice()
{
	ReleaseRenderTarget();
	if( swapChain )
		swapChain->Release();
	if( context )
		context->Release();
	if( device )
		device->Release();
	swapChain = nullptr;
	context   = nullptr;
	device    = nullptr;
}

LRESULT WINAPI WndProc( HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam )
{
	if( ImGui_ImplWin32_WndProcHandler( hwnd, msg, wParam, lParam ) )
		return true;
	switch( msg )
	{
	case WM_SIZE:
		if( wParam != SIZE_MINIMIZED )
		{
			resizeWidth  = LOWORD( lParam );
			resizeHeight = HIWORD( lParam );
		}
		return 0;
	case WM_APP_RAISE:
		ShowWindow( hwnd, SW_RESTORE );
		SetForegroundWindow( hwnd );
		return 0;
	case WM_SYSCOMMAND:
		if( ( wParam & 0xfff0 ) == SC_KEYMENU )// Alt would open a window menu
			return 0;
		break;
	case WM_DESTROY:
		PostQuitMessage( 0 );
		return 0;
	}
	return DefWindowProcW( hwnd, msg, wParam, lParam );
}

HMODULE ThisModule()
{
	HMODULE module = nullptr;
	GetModuleHandleExW( GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
	                    (LPCWSTR)&ThisModule, &module );
	return module;
}

void Run()
{
	ImGui_ImplWin32_EnableDpiAwareness();
	const HMODULE module = ThisModule();
	WNDCLASSEXW wc       = { sizeof( wc ), CS_CLASSDC, WndProc, 0L, 0L, module, nullptr, LoadCursor( nullptr, IDC_ARROW ), nullptr, nullptr, L"TahuaAudioLinkEditor", nullptr };
	RegisterClassExW( &wc );
	HWND hwnd = CreateWindowW( wc.lpszClassName, L"Tahua AudioLink", WS_OVERLAPPEDWINDOW, 80, 80, 1440, 960, nullptr, nullptr, module, nullptr );
	if( !hwnd || !CreateDevice( hwnd ) )
	{
		if( hwnd )
			DestroyWindow( hwnd );
		ReleaseDevice();
		UnregisterClassW( wc.lpszClassName, module );
		alive = false;
		return;
	}
	window = hwnd;
	ShowWindow( hwnd, SW_SHOWDEFAULT );
	UpdateWindow( hwnd );
	SetForegroundWindow( hwnd );

	IMGUI_CHECKVERSION();
	ImGui::CreateContext();
	ImPlot::CreateContext();
	ImGuiIO& io    = ImGui::GetIO();
	io.IniFilename = nullptr;// nothing written next to Resolume
	ImGui::StyleColorsDark();
	ImPlot::StyleColorsDark();
	const float scale = ImGui_ImplWin32_GetDpiScaleForHwnd( hwnd );
	ImGui::GetStyle().ScaleAllSizes( scale );
	ImGui::GetStyle().FrameRounding = 4.0f * scale;
	// Segoe UI covers the accents of the French labels; the built-in font is the fallback.
	if( !io.Fonts->AddFontFromFileTTF( "C:\\Windows\\Fonts\\segoeui.ttf", 17.0f * scale ) )
		io.Fonts->AddFontDefault();

	ImGui_ImplWin32_Init( hwnd );
	ImGui_ImplDX11_Init( device, context );

	EditorUi ui;
	bool onTop = false;
	bool done  = false;
	while( !done && !quit )
	{
		MSG msg;
		while( PeekMessage( &msg, nullptr, 0U, 0U, PM_REMOVE ) )
		{
			TranslateMessage( &msg );
			DispatchMessage( &msg );
			if( msg.message == WM_QUIT )
				done = true;
		}
		if( done || quit )
			break;
		if( IsIconic( hwnd ) )
		{
			Sleep( 50 );
			continue;
		}
		if( resizeWidth != 0 && resizeHeight != 0 )
		{
			ReleaseRenderTarget();
			swapChain->ResizeBuffers( 0, resizeWidth, resizeHeight, DXGI_FORMAT_UNKNOWN, 0 );
			resizeWidth = resizeHeight = 0;
			CreateRenderTarget();
		}

		std::shared_ptr< Engine > shown;
		{
			std::lock_guard< std::mutex > lock( mutex );
			shown = engine;
		}
		ImGui_ImplDX11_NewFrame();
		ImGui_ImplWin32_NewFrame();
		ImGui::NewFrame();
		if( shown )
			ui.Draw( *shown );
		ImGui::Render();
		const float clear[ 4 ] = { 0.08f, 0.08f, 0.09f, 1.0f };
		context->OMSetRenderTargets( 1, &renderView, nullptr );
		context->ClearRenderTargetView( renderView, clear );
		ImGui_ImplDX11_RenderDrawData( ImGui::GetDrawData() );
		swapChain->Present( 1, 0 );// vsync

		if( ui.alwaysOnTop != onTop )
		{
			onTop = ui.alwaysOnTop;
			SetWindowPos( hwnd, onTop ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE );
		}
	}

	ImGui_ImplDX11_Shutdown();
	ImGui_ImplWin32_Shutdown();
	ImPlot::DestroyContext();
	ImGui::DestroyContext();
	ReleaseDevice();
	window = nullptr;
	DestroyWindow( hwnd );
	UnregisterClassW( wc.lpszClassName, module );
	alive = false;
}

}//End anonymous namespace

void ShowEditor( std::shared_ptr< Engine > newEngine )
{
	std::lock_guard< std::mutex > lock( mutex );
	engine = std::move( newEngine );
	if( alive )
	{
		if( HWND hwnd = window )
			PostMessageW( hwnd, WM_APP_RAISE, 0, 0 );
		return;
	}
	if( thread.joinable() )// closed by the user earlier
		thread.join();
	quit   = false;
	alive  = true;
	thread = std::thread( Run );
}

void DetachEditor( const Engine* detached )
{
	std::thread finishing;
	{
		std::lock_guard< std::mutex > lock( mutex );
		if( engine.get() != detached )
			return;
		engine.reset();
		quit = true;
		if( HWND hwnd = window )
			PostMessageW( hwnd, WM_NULL, 0, 0 );// wake the message loop
		finishing = std::move( thread );
	}
	if( finishing.joinable() )
		finishing.join();
}

}//End namespace audiolink
