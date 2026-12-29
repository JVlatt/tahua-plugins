#include "Osc.h"
#include <cstring>
#include <vector>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment( lib, "ws2_32.lib" )
using SocketLength = int;
static void CloseSocket( intptr_t s )
{
	closesocket( (SOCKET)s );
}
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
using SocketLength = socklen_t;
static void CloseSocket( intptr_t s )
{
	close( (int)s );
}
#endif

namespace audiolink
{
static_assert( sizeof( sockaddr_in ) <= 16, "sockaddr_in does not fit" );

OscSender::OscSender()
{
#ifdef _WIN32
	WSADATA data;
	WSAStartup( MAKEWORD( 2, 2 ), &data );
#endif
}

OscSender::~OscSender()
{
	if( socketHandle != -1 )
		CloseSocket( socketHandle );
#ifdef _WIN32
	WSACleanup();
#endif
}

void OscSender::SetTarget( const std::string& newHost, int newPort )
{
	if( newHost == host && newPort == port && socketHandle != -1 )
		return;
	host  = newHost;
	port  = newPort;
	valid = false;
	if( socketHandle == -1 )
	{
		socketHandle = (intptr_t)socket( AF_INET, SOCK_DGRAM, IPPROTO_UDP );
		if( socketHandle < 0 )
		{
			socketHandle = -1;
			return;
		}
	}
	sockaddr_in address = {};
	address.sin_family  = AF_INET;
	address.sin_port    = htons( (unsigned short)port );
	valid               = inet_pton( AF_INET, host.c_str(), &address.sin_addr ) == 1;
	std::memcpy( target, &address, sizeof( address ) );
}

static void Pad( std::vector< char >& packet )
{
	do
		packet.push_back( '\0' );
	while( packet.size() % 4 != 0 );
}

void OscSender::Send( const std::string& address, char tag, uint32_t bits )
{
	if( !valid || address.empty() || address[ 0 ] != '/' )
		return;
	std::vector< char > packet( address.begin(), address.end() );
	Pad( packet );
	packet.push_back( ',' );
	packet.push_back( tag );
	Pad( packet );
	for( int shift = 24; shift >= 0; shift -= 8 )// OSC arguments are big-endian
		packet.push_back( (char)( ( bits >> shift ) & 0xFF ) );
	sendto( (decltype( socket( 0, 0, 0 ) ))socketHandle, packet.data(), (int)packet.size(), 0, (const sockaddr*)target, (SocketLength)sizeof( sockaddr_in ) );
}

void OscSender::SendFloat( const std::string& address, float value )
{
	uint32_t bits;
	std::memcpy( &bits, &value, sizeof( bits ) );
	Send( address, 'f', bits );
}

void OscSender::SendInt( const std::string& address, int32_t value )
{
	Send( address, 'i', (uint32_t)value );
}

}//End namespace audiolink
