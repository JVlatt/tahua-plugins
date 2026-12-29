#pragma once
#include <cstdint>
#include <string>

namespace audiolink
{
// Fire-and-forget OSC messages over UDP (one float or one int argument).
class OscSender
{
public:
	OscSender();
	~OscSender();
	OscSender( const OscSender& )            = delete;
	OscSender& operator=( const OscSender& ) = delete;

	// Reopens the socket only when the target changed.
	void SetTarget( const std::string& host, int port );
	void SendFloat( const std::string& address, float value );
	void SendInt( const std::string& address, int32_t value );

private:
	void Send( const std::string& address, char tag, uint32_t bits );

	intptr_t socketHandle = -1;
	std::string host;
	int port = 0;
	unsigned char target[ 16 ] = {};// sockaddr_in
	bool valid = false;
};

}//End namespace audiolink
