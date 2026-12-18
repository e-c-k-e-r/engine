#pragma once

#include <uf/config.h>
#include "universal.h"

#if UF_ENV_WINDOWS
#include <cstdint>
// (windows.h's handles as it declares them: what includes this does not need it)
struct HWND__; struct HICON__;
namespace spec {
	namespace win32 {
		class UF_API Window : public spec::uni::Window {
		public:
			typedef HWND__* 						handle_t;
			typedef void* 							context_t;

		/*
			typedef spec::uni::Window::title_t 		title_t;
			typedef spec::uni::Window::vector_t 	vector_t;
		*/
			intptr_t 								m_callback; // (LONG_PTR)
		protected:
			spec::win32::Window::handle_t 			m_handle;
			spec::win32::Window::context_t* 		m_context;
			HICON__*								m_cursor; // (HCURSOR)
			HICON__* 								m_icon;
			
			spec::win32::Window::vector_t 			m_lastSize;
			bool 									m_keyRepeatEnabled;
			bool 									m_resizing;
			bool 									m_mouseInside;
			bool 									m_mouseGrabbed;
			uint16_t 								m_surrogate;
			bool 									m_syncParse;
			bool 									m_asyncParse;
		public:
		// 	C-tors
			UF_API_CALL Window();
			UF_API_CALL Window( spec::win32::Window::handle_t );
			UF_API_CALL Window( const spec::win32::Window::vector_t& size, const spec::win32::Window::title_t& title = "Window" );
			/*virtual*/ void UF_API_CALL create( const spec::win32::Window::vector_t& size, const spec::win32::Window::title_t& title = "Window" );
		// 	D-tors
			/*virtual*/ ~Window();
			void UF_API_CALL terminate();
		// 	Gets
			void* UF_API_CALL getHandle() const;
			/*virtual*/ spec::win32::Window::vector_t UF_API_CALL getPosition() const;
			/*virtual*/ spec::win32::Window::vector_t UF_API_CALL getSize() const;
			/*virtual*/ size_t UF_API_CALL getRefreshRate() const;
		// 	Attribute modifiers
			/*virtual*/ void UF_API_CALL setPosition( const spec::win32::Window::vector_t& position );
			/*virtual*/ void UF_API_CALL centerWindow();
			/*virtual*/ void UF_API_CALL setMousePosition( const spec::win32::Window::vector_t& position );
			/*virtual*/ spec::win32::Window::vector_t UF_API_CALL getMousePosition();
			/*virtual*/ void UF_API_CALL setSize( const spec::win32::Window::vector_t& size );
			/*virtual*/ void UF_API_CALL setTitle( const spec::win32::Window::title_t& title );
			/*virtual*/ void UF_API_CALL setIcon( const spec::win32::Window::vector_t& size, uint8_t* pixels );
			/*virtual*/ void UF_API_CALL setVisible( bool visibility );
			/*virtual*/ void UF_API_CALL setCursorVisible( bool visibility );
			/*virtual*/ void UF_API_CALL setKeyRepeatEnabled( bool state );
			/*virtual*/ void UF_API_CALL setMouseGrabbed(bool state);
		
			/*virtual*/ void UF_API_CALL requestFocus();
			/*virtual*/ bool UF_API_CALL hasFocus() const;
		// 	Update
			/*virtual*/ void UF_API_CALL bufferInputs();
			/*virtual*/ void UF_API_CALL processEvents();
			bool UF_API_CALL isKeyPressed_v(const uf::stl::string&);
			bool UF_API_CALL pollEvents( bool block = false );
		// 	Win32 specific functions
			void UF_API_CALL registerWindowClass();
			void UF_API_CALL processEvent(unsigned int message, uintptr_t wParam, intptr_t lParam); // (UINT, WPARAM, LPARAM)
			void UF_API_CALL grabMouse(bool state);
			
			void UF_API_CALL setTracking(bool state);
			pod::Vector2ui UF_API_CALL getResolution_v();
			void UF_API_CALL toggleFullscreen( bool borderless = false );
			bool UF_API_CALL remake();
			Native UF_API_CALL native() const;
			static uf::stl::string UF_API_CALL getKey(uintptr_t key, intptr_t flags); // (WPARAM, LPARAM)

			void display();
			void blit( const uint32_t* argb, const vector_t& size );
		};
	}
	typedef spec::win32::Window Window;
}
#endif