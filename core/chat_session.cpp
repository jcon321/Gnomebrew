#include "chat_session.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <random>

namespace
{
#ifdef _WIN32
	using Socket = SOCKET;
	const Socket NoSocket = INVALID_SOCKET;
	void CloseSocket(Socket s) { closesocket(s); }
	bool StartSockets()
	{
		static bool started = [] {
			WSADATA data;
			return WSAStartup(MAKEWORD(2, 2), &data) == 0;
		}();
		return started;
	}
#else
	using Socket = int;
	const Socket NoSocket = -1;
	void CloseSocket(Socket s) { close(s); }
	bool StartSockets() { return true; }
#endif

	// UdpLibrary's protocol opcodes (the second byte after a 0).
	enum : uint8_t
	{
		OpPadding = 0x00, // 0 0: an application packet whose own first byte is 0
		OpSessionRequest = 0x01,
		OpSessionResponse = 0x02,
		OpCombined = 0x03,
		OpSessionDisconnect = 0x05,
		OpKeepAlive = 0x06,
		OpPacket = 0x09,   // ..0x0c, channels 1..4
		OpFragment = 0x0d, // ..0x10
		OpOutOfOrderAck = 0x11, // ..0x14
		OpAck = 0x15,      // ..0x18
		OpAppCombined = 0x19,
		OpOutboundPing = 0x1c,
		OpUnreachable = 0x1d,
		OpRequestRemap = 0x1e,
	};

	// The encodings OP_SessionResponse can name for its two passes.
	enum : uint8_t { EncodeNone = 0, EncodeCompression = 1, EncodeXor = 4 };

	// ChannelServerApi::ChannelServerApi's UdpManager parameters (the defaults are
	// InitializeNetworkConnectionDefaults' @005511ec).
	constexpr uint32_t ProtocolVersion = 2;
	constexpr uint32_t MaxRawPacket = 512;     // +0x34
	constexpr uint64_t RequestEveryMs = 5000;  // +0x54: OP_SessionRequest again
	constexpr uint64_t ConnectTimeoutMs = 30000; // NetworkManager_CreateNetworkConnection's
	constexpr uint64_t HoldMs = 20;            // +0x2c: sends held to go out together
	constexpr size_t HoldBytes = 0x100;        // +0x30
	constexpr size_t MaxOutstandingPackets = 24, MaxOutstandingBytes = 10000, MaxInstanding = 24;
	constexpr int ResendPercent = 125, ResendAdjustMs = 200; // the channel's resend delay: 125% of the ping + 200
	constexpr uint64_t SilentMs = 30000;       // ChannelServerApi::GiveTime closes a connection this quiet

	uint32_t Crc32Table[256];
	bool MakeCrcTable()
	{
		for (uint32_t i = 0; i < 256; ++i) {
			uint32_t c = i;
			for (int k = 0; k < 8; ++k)
				c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
			Crc32Table[i] = c;
		}
		return true;
	}

	// UdpLibrary's CRC: CRC-32 run over the key's four bytes (low first), then the packet.
	uint32_t Crc(const uint8_t *data, size_t size, uint32_t key)
	{
		static bool made = MakeCrcTable();
		(void)made;
		uint32_t crc = 0xffffffffu;
		for (int i = 0; i < 4; ++i)
			crc = (crc >> 8) ^ Crc32Table[(crc ^ (key >> (i * 8))) & 0xff];
		for (size_t i = 0; i < size; ++i)
			crc = (crc >> 8) ^ Crc32Table[(crc ^ data[i]) & 0xff];
		return ~crc;
	}

	void PutBe16(std::vector<uint8_t> &out, size_t at, uint16_t v)
	{
		out[at] = static_cast<uint8_t>(v >> 8);
		out[at + 1] = static_cast<uint8_t>(v);
	}
	void AppendBe32(std::vector<uint8_t> &out, uint32_t v)
	{
		for (int shift = 24; shift >= 0; shift -= 8)
			out.push_back(static_cast<uint8_t>(v >> shift));
	}
	uint16_t Be16(const uint8_t *p) { return static_cast<uint16_t>(p[0] << 8 | p[1]); }
	uint32_t Be32(const uint8_t *p)
	{
		return static_cast<uint32_t>(p[0]) << 24 | static_cast<uint32_t>(p[1]) << 16 | static_cast<uint32_t>(p[2]) << 8 | p[3];
	}

	bool IsEncoded(const uint8_t *data, size_t size)
	{
		if (size < 2)
			return false;
		if (data[0] != 0)
			return true;
		uint8_t op = data[1];
		return op != OpSessionRequest && op != OpSessionResponse && op != OpUnreachable && op != OpRequestRemap;
	}

	// The XOR pass: each four bytes against the last four sent (the key first), the rest against
	// the last key's low byte.
	void Xor(uint8_t *data, size_t size, uint32_t key, bool encode)
	{
		size_t i = 0;
		for (; i + 4 <= size; i += 4) {
			uint32_t in;
			std::memcpy(&in, data + i, 4);
			uint32_t out = in ^ key;
			key = encode ? out : in;
			std::memcpy(data + i, &out, 4);
		}
		uint8_t low = static_cast<uint8_t>(key);
		for (; i < size; ++i)
			data[i] ^= low;
	}

	// EQMacEmu's CompareSequence (its 30000, Sony's cHardMaxOutstandingPackets).
	int CompareSequence(uint16_t expected, uint16_t actual)
	{
		int diff = static_cast<int>(actual) - static_cast<int>(expected);
		if (diff == 0)
			return 0;
		if (diff > 0)
			return diff > 30000 ? -1 : 1;
		return diff < -30000 ? 1 : -1;
	}
}

// One UdpLibrary connection, the client's side, channel 1 reliable (the only one ChannelServerApi
// sends on: UdpConnection::Send's 4, cUdpChannelReliable1).
struct ChatService::Connection
{
	enum State { Negotiating = 0, Connected = 1, Disconnected = 2 }; // +0x20

	struct Sent
	{
		std::vector<uint8_t> packet;
		uint64_t first_ms = 0, last_ms = 0;
		int resent = 0;
		size_t data = 0;
	};
	struct Stream
	{
		uint16_t in = 0;                                    // the next reliable packet we expect
		std::map<uint16_t, std::vector<uint8_t>> early;     // ones ahead of it
		std::vector<uint8_t> fragment;                      // a packet coming in parts
		uint32_t fragment_total = 0;
	};

	Socket socket = NoSocket;
	sockaddr_in to{};
	State state = Negotiating;
	uint32_t code = 0, key = 0;
	int crc_bytes = 0;
	uint8_t encode[2] = {EncodeNone, EncodeNone};
	uint32_t max_packet = MaxRawPacket;
	uint64_t started_ms = 0, requested_ms = 0, sent_ms = 0, heard_ms = 0;
	bool started = false, requested = false;
	uint64_t keep_alive_ms = 44000;

	Stream streams[4];
	int64_t out_next = 0;      // the next reliable id to send
	std::map<int64_t, Sent> sent; // sent and not acked, by id
	size_t outstanding = 0;
	std::deque<std::vector<uint8_t>> waiting; // reliable packets past the window, their sequence unset
	uint64_t ping_ms = 800;

	std::vector<std::vector<uint8_t>> held; // UdpConnection's multi buffer
	size_t held_bytes = 0;
	uint64_t held_ms = 0;

	std::deque<std::vector<uint8_t>> received; // application packets, in order

	~Connection()
	{
		if (socket != NoSocket)
			CloseSocket(socket);
	}

	bool Open(const std::string &host, uint16_t port)
	{
		if (!StartSockets())
			return false;
		addrinfo hints{};
		hints.ai_family = AF_INET;
		hints.ai_socktype = SOCK_DGRAM;
		addrinfo *list = nullptr;
		if (getaddrinfo(host.c_str(), nullptr, &hints, &list) != 0 || !list)
			return false;
		to = *reinterpret_cast<sockaddr_in *>(list->ai_addr);
		to.sin_port = htons(port);
		freeaddrinfo(list);
		socket = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
		if (socket == NoSocket)
			return false;
#ifdef _WIN32
		u_long nonblocking = 1;
		ioctlsocket(socket, FIONBIO, &nonblocking);
#else
		fcntl(socket, F_SETFL, fcntl(socket, F_GETFL, 0) | O_NONBLOCK);
#endif
		// initializeNetworkConnection @00552212: rand() << 16 | rand().
		std::random_device random;
		code = static_cast<uint32_t>(random());
		return true;
	}

	void Raw(const uint8_t *data, size_t size, uint64_t now_ms)
	{
		if (socket == NoSocket)
			return;
		sendto(socket, reinterpret_cast<const char *>(data), static_cast<int>(size), 0, reinterpret_cast<const sockaddr *>(&to),
			sizeof(to));
		sent_ms = now_ms;
	}

	// UdpConnection::PhysicalSend: the encoding passes and the CRC on all but the session packets.
	void Physical(std::vector<uint8_t> packet, uint64_t now_ms)
	{
		if (IsEncoded(packet.data(), packet.size())) {
			size_t clear = packet[0] == 0 ? 2 : 1;
			for (uint8_t pass : encode)
				if (pass == EncodeXor)
					Xor(packet.data() + clear, packet.size() - clear, key, true);
			if (crc_bytes > 0) {
				uint32_t crc = Crc(packet.data(), packet.size(), key);
				for (int i = crc_bytes - 1; i >= 0; --i)
					packet.push_back(static_cast<uint8_t>(crc >> (i * 8)));
			}
		}
		Raw(packet.data(), packet.size(), now_ms);
	}

	void Flush(uint64_t now_ms) // UdpLibrary_UdpConnection_FlushMultiBuffer
	{
		if (held.empty())
			return;
		if (held.size() == 1)
			Physical(std::move(held.front()), now_ms);
		else {
			std::vector<uint8_t> combined = {0, OpCombined};
			for (const auto &p : held) {
				combined.push_back(static_cast<uint8_t>(p.size()));
				combined.insert(combined.end(), p.begin(), p.end());
			}
			Physical(std::move(combined), now_ms);
		}
		held.clear();
		held_bytes = 0;
	}

	// BufferedSend: held for the multi buffer, an ack replacing one of the same channel's held
	// since an out-of-order ack.
	void Buffered(std::vector<uint8_t> packet, uint64_t now_ms)
	{
		if (packet.size() > 0xff) {
			Flush(now_ms);
			Physical(std::move(packet), now_ms);
			return;
		}
		if (packet.size() == 4 && packet[0] == 0 && packet[1] >= OpAck && packet[1] <= OpAck + 3) {
			for (auto it = held.rbegin(); it != held.rend(); ++it) {
				if (it->size() != 4 || (*it)[0] != 0)
					continue;
				if ((*it)[1] == packet[1] - OpAck + OpOutOfOrderAck)
					break;
				if ((*it)[1] == packet[1]) {
					*it = std::move(packet);
					return;
				}
			}
		}
		size_t combined = 2 + crc_bytes + held_bytes + held.size() + 1 + packet.size();
		if (combined > max_packet)
			Flush(now_ms);
		if (held.empty())
			held_ms = now_ms;
		held_bytes += packet.size();
		held.push_back(std::move(packet));
		if (held_bytes + held.size() > HoldBytes)
			Flush(now_ms);
	}

	void SendRequest(uint64_t now_ms)
	{
		std::vector<uint8_t> request = {0, OpSessionRequest};
		AppendBe32(request, ProtocolVersion);
		AppendBe32(request, code);
		AppendBe32(request, MaxRawPacket);
		Raw(request.data(), request.size(), now_ms);
		requested_ms = now_ms;
		requested = true;
	}

	void Close(uint64_t now_ms) // closeUdpConnection
	{
		if (state == Connected) {
			Flush(now_ms);
			std::vector<uint8_t> bye = {0, OpSessionDisconnect};
			AppendBe32(bye, code);
			Physical(std::move(bye), now_ms);
		}
		state = Disconnected;
	}

	size_t MaxReliableData() const { return max_packet - crc_bytes - 4; }

	void SendWaiting(uint64_t now_ms)
	{
		while (!waiting.empty() && sent.size() < MaxOutstandingPackets && outstanding < MaxOutstandingBytes) {
			std::vector<uint8_t> packet = std::move(waiting.front());
			waiting.pop_front();
			int64_t id = out_next++;
			PutBe16(packet, 2, static_cast<uint16_t>(id & 0xffff));
			Sent s;
			s.packet = packet;
			s.first_ms = s.last_ms = now_ms;
			s.data = packet.size() - 4;
			outstanding += s.data;
			sent.emplace(id, std::move(s));
			Buffered(std::move(packet), now_ms);
		}
	}

	// UdpConnection::Send on channel 1: one packet, or fragments when it's too big for one.
	void SendReliable(const uint8_t *data, size_t size, uint64_t now_ms)
	{
		size_t room = MaxReliableData();
		if (size <= room) {
			std::vector<uint8_t> packet = {0, OpPacket, 0, 0};
			packet.insert(packet.end(), data, data + size);
			waiting.push_back(std::move(packet));
		}
		else {
			size_t used = 0;
			bool first = true;
			while (used < size) {
				std::vector<uint8_t> packet = {0, OpFragment, 0, 0};
				size_t part = room;
				if (first) {
					AppendBe32(packet, static_cast<uint32_t>(size));
					part -= 4;
					first = false;
				}
				part = std::min(part, size - used);
				packet.insert(packet.end(), data + used, data + used + part);
				used += part;
				waiting.push_back(std::move(packet));
			}
		}
		if (state == Connected)
			SendWaiting(now_ms);
	}

	int64_t OutgoingId(uint16_t stamp) const
	{
		int64_t id = static_cast<int64_t>(stamp) | (out_next & ~static_cast<int64_t>(0xffff));
		if (id > out_next)
			id -= 0x10000;
		return id;
	}

	void Acked(const Sent &s, uint64_t now_ms)
	{
		if (s.resent == 0)
			ping_ms = (ping_ms * 3 + (now_ms - s.first_ms)) / 4;
		outstanding -= std::min(outstanding, s.data);
	}

	void Ack(uint16_t stamp, uint64_t now_ms)
	{
		int64_t id = OutgoingId(stamp);
		if (id >= out_next)
			return;
		bool any = false;
		for (auto it = sent.begin(); it != sent.end() && it->first <= id;) {
			Acked(it->second, now_ms);
			it = sent.erase(it);
			any = true;
		}
		if (any)
			SendWaiting(now_ms);
	}

	void OutOfOrderAck(uint16_t stamp, uint64_t now_ms)
	{
		auto it = sent.find(OutgoingId(stamp));
		if (it == sent.end())
			return;
		Acked(it->second, now_ms);
		sent.erase(it);
		SendWaiting(now_ms);
	}

	void SendAck(uint8_t op, int stream, uint16_t seq, uint64_t now_ms)
	{
		std::vector<uint8_t> ack = {0, static_cast<uint8_t>(op + stream), 0, 0};
		PutBe16(ack, 2, seq);
		Buffered(std::move(ack), now_ms);
	}

	void Resend(uint64_t now_ms)
	{
		uint64_t delay = std::min<uint64_t>(ping_ms * ResendPercent / 100 + ResendAdjustMs, 5000);
		for (auto &[id, s] : sent) {
			if (now_ms - s.last_ms < delay)
				continue;
			s.last_ms = now_ms;
			++s.resent;
			Buffered(s.packet, now_ms);
		}
	}

	// One reliable packet in its turn: a whole one, or a part of one.
	void Deliver(int stream, const uint8_t *data, size_t size, bool fragment, uint64_t now_ms)
	{
		Stream &s = streams[stream];
		if (!fragment) {
			Decoded(data + 4, size - 4, now_ms);
			return;
		}
		size_t at = 4;
		if (s.fragment_total == 0) {
			if (size < 8)
				return;
			s.fragment_total = Be32(data + 4);
			s.fragment.clear();
			at = 8;
		}
		s.fragment.insert(s.fragment.end(), data + at, data + size);
		if (s.fragment.size() >= s.fragment_total) {
			std::vector<uint8_t> whole = std::move(s.fragment);
			whole.resize(s.fragment_total);
			s.fragment.clear();
			s.fragment_total = 0;
			Decoded(whole.data(), whole.size(), now_ms);
		}
	}

	void Reliable(int stream, const uint8_t *data, size_t size, bool fragment, uint64_t now_ms)
	{
		if (size <= 4)
			return;
		Stream &s = streams[stream];
		uint16_t seq = Be16(data + 2);
		int order = CompareSequence(s.in, seq);
		if (order > 0) {
			if (static_cast<uint16_t>(seq - s.in) >= MaxInstanding)
				return;
			s.early.emplace(seq, std::vector<uint8_t>(data, data + size));
			SendAck(OpOutOfOrderAck, stream, seq, now_ms);
			return;
		}
		if (order < 0) {
			SendAck(OpAck, stream, static_cast<uint16_t>(s.in - 1), now_ms);
			return;
		}
		SendAck(OpAck, stream, seq, now_ms);
		++s.in;
		Deliver(stream, data, size, fragment, now_ms);
		// The ones that came early, now in their turn.
		for (auto it = s.early.find(s.in); it != s.early.end(); it = s.early.find(s.in)) {
			std::vector<uint8_t> next = std::move(it->second);
			s.early.erase(it);
			SendAck(OpAck, stream, s.in, now_ms);
			++s.in;
			Deliver(stream, next.data(), next.size(), next[1] >= OpFragment && next[1] <= OpFragment + 3, now_ms);
		}
	}

	// A packet with its CRC checked and its encoding undone.
	void Decoded(const uint8_t *data, size_t size, uint64_t now_ms)
	{
		if (size == 0)
			return;
		if (data[0] != 0) {
			received.emplace_back(data, data + size);
			return;
		}
		if (size < 2)
			return;
		uint8_t op = data[1];
		switch (op) {
		case OpPadding:
			if (size > 1)
				received.emplace_back(data + 1, data + size);
			break;
		case OpSessionResponse:
			if (state == Negotiating && size >= 17 && Be32(data + 2) == code) {
				uint32_t their_max = Be32(data + 13);
				if (data[10] > 4 || their_max < 64)
					break;
				key = Be32(data + 6);
				crc_bytes = data[10];
				encode[0] = data[11];
				encode[1] = data[12];
				max_packet = std::min(MaxRawPacket, their_max);
				state = Connected;
				SendWaiting(now_ms);
			}
			break;
		case OpCombined: {
			size_t at = 2;
			while (at < size) {
				size_t length = data[at++];
				if (length == 0 || length > size - at)
					return;
				Decoded(data + at, length, now_ms);
				at += length;
			}
			break;
		}
		case OpAppCombined: {
			size_t at = 2;
			while (at < size) {
				size_t length = data[at];
				if (length == 0xff) {
					if (size - at < 3)
						return;
					if (data[at + 1] == 0xff && data[at + 2] == 0xff) {
						if (size - at < 7)
							return;
						length = Be32(data + at + 3);
						at += 7;
					}
					else {
						length = Be16(data + at + 1);
						at += 3;
					}
				}
				else
					at += 1;
				if (length == 0 || length > size - at)
					return;
				Decoded(data + at, length, now_ms);
				at += length;
			}
			break;
		}
		case OpSessionDisconnect:
			if (size >= 6 && Be32(data + 2) == code)
				state = Disconnected;
			break;
		case OpUnreachable:
			state = Disconnected;
			break;
		default:
			if (op >= OpPacket && op < OpPacket + 4)
				Reliable(op - OpPacket, data, size, false, now_ms);
			else if (op >= OpFragment && op < OpFragment + 4)
				Reliable(op - OpFragment, data, size, true, now_ms);
			else if (op >= OpAck && op < OpAck + 4 && size >= 4) {
				if (op == OpAck)
					Ack(Be16(data + 2), now_ms);
			}
			else if (op >= OpOutOfOrderAck && op < OpOutOfOrderAck + 4 && size >= 4) {
				if (op == OpOutOfOrderAck)
					OutOfOrderAck(Be16(data + 2), now_ms);
			}
			// OP_KeepAlive, OP_OutboundPing and the rest: nothing to do but having heard it.
			break;
		}
	}

	// UdpManager_ReceiveUdpPacket: one datagram from the server.
	void Receive(uint8_t *data, size_t size, uint64_t now_ms)
	{
		if (size < 2 || size > max_packet)
			return;
		bool encoded = IsEncoded(data, size);
		if (state == Negotiating && encoded)
			return; // nothing but OP_SessionResponse until it comes
		heard_ms = now_ms;
		if (!encoded) {
			Decoded(data, size, now_ms);
			return;
		}
		size_t clear = data[0] == 0 ? 2 : 1;
		if (size < clear + crc_bytes)
			return;
		if (crc_bytes > 0) {
			uint32_t crc = Crc(data, size - crc_bytes, key);
			uint32_t mask = crc_bytes == 4 ? 0xffffffffu : (1u << (crc_bytes * 8)) - 1;
			uint32_t wire = 0;
			for (int i = 0; i < crc_bytes; ++i)
				wire = wire << 8 | data[size - crc_bytes + i];
			if ((crc & mask) != wire)
				return;
			size -= crc_bytes;
		}
		for (int pass = 1; pass >= 0; --pass) {
			if (encode[pass] == EncodeXor)
				Xor(data + clear, size - clear, key, false);
			else if (encode[pass] == EncodeCompression)
				return; // EQMacEmu's chat server sends none; we don't take compressed packets
		}
		Decoded(data, size, now_ms);
	}

	// UdpManager::GiveTime for this connection: what came, then ProcessNetworkConnectionState.
	void GiveTime(uint64_t now_ms)
	{
		if (!started) {
			started = true;
			started_ms = now_ms;
			heard_ms = now_ms;
		}
		if (socket == NoSocket) {
			state = Disconnected;
			return;
		}
		uint8_t buffer[2048];
		for (;;) {
			sockaddr_in from{};
			socklen_t from_size = sizeof(from);
			auto got = recvfrom(socket, reinterpret_cast<char *>(buffer), sizeof(buffer), 0, reinterpret_cast<sockaddr *>(&from),
				&from_size);
			if (got <= 0)
				break;
			if (from.sin_addr.s_addr != to.sin_addr.s_addr || from.sin_port != to.sin_port)
				continue;
			Receive(buffer, static_cast<size_t>(got), now_ms);
			if (state == Disconnected)
				return;
		}
		if (state == Negotiating) {
			if (now_ms - started_ms > ConnectTimeoutMs) {
				state = Disconnected; // closeUdpConnection(5)
				return;
			}
			if (!requested || now_ms - requested_ms >= RequestEveryMs)
				SendRequest(now_ms);
			return;
		}
		if (state != Connected)
			return;
		Resend(now_ms);
		if (!held.empty() && now_ms - held_ms >= HoldMs)
			Flush(now_ms);
		if (now_ms - sent_ms >= keep_alive_ms) {
			std::vector<uint8_t> keep = {0, OpKeepAlive};
			Physical(std::move(keep), now_ms);
		}
	}
};

namespace
{
	uint64_t SteadyMs()
	{
		return static_cast<uint64_t>(
			std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
	}

	bool SameNoCase(const std::string &a, const std::string &b)
	{
		if (a.size() != b.size())
			return false;
		for (size_t i = 0; i < a.size(); ++i)
			if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
				return false;
		return true;
	}

	// The next of the packet's 0-terminated strings, from `at`.
	std::string NextString(const std::vector<uint8_t> &packet, size_t &at)
	{
		std::string out;
		while (at < packet.size() && packet[at] != 0)
			out += static_cast<char>(packet[at++]);
		if (at < packet.size())
			++at;
		return out;
	}

	// ChannelServerApi_GetNextField (@0049ce9f): a field up to `separator`, the spaces around it
	// gone, quotes kept out.
	std::string NextField(const std::string &text, size_t &at, char separator)
	{
		auto space = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f'; };
		while (at < text.size() && space(text[at]))
			++at;
		std::string out;
		if (at < text.size() && text[at] == '"') {
			++at;
			while (at < text.size() && text[at] != '"')
				out += text[at++];
			if (at < text.size())
				++at;
		}
		while (at < text.size() && text[at] != '\n' && text[at] != '\r' && text[at] != separator)
			out += text[at++];
		if (at < text.size() && text[at] == separator)
			++at;
		while (!out.empty() && space(out.back()))
			out.pop_back();
		return out;
	}
}

ChatService::Server ChatService::ParseServer(const std::string &text)
{
	Server server;
	size_t at = 0;
	server.host = NextField(text, at, ',').substr(0, 255);
	server.port = std::atoi(NextField(text, at, ',').c_str());
	server.player = NextField(text, at, ',').substr(0, 255);
	server.key = NextField(text, at, ',').substr(0, 255);
	return server;
}

ChatService::ChatService(const std::string &host, uint16_t port, const std::string &player, const std::string &key,
	bool keep_alive)
	: m_host(host), m_port(port), m_player(player.substr(0, 47)), m_key(key.substr(0, 47))
{
	// The player's name up to its first '.', the dot kept: the prefix taken off names.
	size_t dot = m_player.find('.');
	if (dot != std::string::npos)
		m_prefix = m_player.substr(0, dot + 1);
	m_connection = std::make_unique<Connection>();
	m_connection->keep_alive_ms = keep_alive ? 0x39d0 : 44000;
	if (!m_connection->Open(host, port)) {
		m_connection->state = Connection::Disconnected;
		m_open_failed = true;
	}
}

ChatService::~ChatService()
{
	if (m_connection)
		m_connection->Close(SteadyMs());
}

ChatService::Status ChatService::GetStatus() const
{
	if (!m_connection)
		return None;
	if (m_connection->state == Connection::Negotiating)
		return Connecting;
	if (m_connection->state == Connection::Connected)
		return m_logged_in ? LoggedIn : Connected;
	return None;
}

void ChatService::Log(const std::string &line) const
{
	if (m_log)
		m_log(line);
}

std::string ChatService::Channel(int index) const
{
	return index >= 0 && index < ChannelCount() ? m_channels[index] : std::string();
}

int ChatService::FindChannel(const std::string &name) const
{
	for (int i = 0; i < ChannelCount(); ++i)
		if (SameNoCase(m_channels[i], name))
			return i;
	return -1;
}

std::string ChatService::StripPrefix(const std::string &name) const
{
	if (!m_prefix.empty() && name.size() >= m_prefix.size() && SameNoCase(name.substr(0, m_prefix.size()), m_prefix))
		return name.substr(m_prefix.size());
	return name;
}

void ChatService::SendChat(const std::string &text)
{
	if (!m_logged_in || !m_connection || m_connection->state != Connection::Connected)
		return;
	uint64_t now = SteadyMs();
	std::vector<uint8_t> packet;
	packet.push_back(2);
	std::string body = text.substr(0, 8186);
	packet.insert(packet.end(), body.begin(), body.end());
	packet.push_back(0);
	m_connection->SendReliable(packet.data(), packet.size(), now);
	m_connection->Flush(now);
}

void ChatService::GiveTime(uint64_t now_ms, std::vector<Event> &events)
{
	if (!m_connection)
		return;
	Connection &c = *m_connection;
	if (m_open_failed) {
		m_open_failed = false;
		Log("[chat] can't reach " + m_host + ":" + std::to_string(m_port));
	}
	Connection::State before = c.state;
	if (c.state == Connection::Connected) {
		if (!m_login_sent) {
			// Opcode 1: the connect type (ChatServerConnect's 0), the player and the key.
			m_login_sent = true;
			std::vector<uint8_t> login = {1, 0};
			login.insert(login.end(), m_player.begin(), m_player.end());
			login.push_back(0);
			login.insert(login.end(), m_key.begin(), m_key.end());
			login.push_back(0);
			c.SendReliable(login.data(), login.size(), now_ms);
			Log("[chat] logging in as " + m_player);
		}
		// Every 5 s: closed if it has heard nothing in 30.
		if (now_ms - m_checked_ms > 5000) {
			m_checked_ms = now_ms;
			if (now_ms - c.heard_ms > SilentMs) {
				Log("[chat] nothing from the chat server for 30 s: closing");
				c.Close(now_ms);
			}
		}
	}
	c.GiveTime(now_ms);
	if (before == Connection::Negotiating && c.state == Connection::Connected)
		Log("[chat] connected to " + m_host + ":" + std::to_string(m_port));
	if (before != Connection::Disconnected && c.state == Connection::Disconnected)
		Log("[chat] connection closed");
	while (!c.received.empty()) {
		std::vector<uint8_t> packet = std::move(c.received.front());
		c.received.pop_front();
		Process(packet, events);
	}
}

// ChannelManager_ProcessChannelCommand (@0049c6c7).
void ChatService::Process(const std::vector<uint8_t> &packet, std::vector<Event> &events)
{
	if (packet.empty())
		return;
	switch (packet[0]) {
	case 1: // logged in (+0 to CEverQuest, which does nothing with it)
		m_logged_in = packet.size() > 1 && packet[1] != 0;
		Log(m_logged_in ? "[chat] logged in" : "[chat] login refused");
		break;
	case 2: { // the channels we're on (+0x14: nothing)
		m_channels.clear();
		size_t end = 1;
		while (end < packet.size() && packet[end] != 0)
			++end;
		std::string list(packet.begin() + 1, packet.begin() + end);
		size_t at = 0;
		while (at < list.size())
			m_channels.push_back(NextField(list, at, ',').substr(0, 255));
		std::string names;
		for (const auto &name : m_channels)
			names += (names.empty() ? "" : ", ") + name;
		Log("[chat] channels: " + (names.empty() ? std::string("none") : names));
		break;
	}
	case 3:
	case 7: { // a message (7: with data after it, for +8, which does nothing)
		if (packet[0] == 7)
			break;
		size_t at = 1;
		std::string channel = NextString(packet, at);
		std::string sender = NextString(packet, at);
		Event e;
		e.type = Event::Type::Message;
		e.text = NextString(packet, at);
		e.from_me = SameNoCase(sender, m_player);
		e.sender = StripPrefix(sender);
		if (channel.empty())
			e.index = -1;
		else if (channel[0] == '$') {
			// A tell: to us (-4), or one of ours to someone (-3).
			std::string to = channel.substr(1);
			if (SameNoCase(to, m_player)) {
				e.channel = to.substr(std::min(m_prefix.size(), to.size()));
				e.index = -4;
			}
			else {
				e.channel = StripPrefix(to);
				e.index = -3;
			}
		}
		else {
			e.channel = StripPrefix(channel);
			int index = FindChannel(e.channel);
			e.index = index >= 0 ? index : -2;
		}
		events.push_back(std::move(e));
		break;
	}
	case 4:
	case 5: { // channel, then who joined or left it
		size_t at = 1;
		std::string channel = StripPrefix(NextString(packet, at));
		std::string who = StripPrefix(NextString(packet, at));
		int index = FindChannel(channel);
		if (index < 0)
			break;
		Event e;
		e.type = packet[0] == 4 ? Event::Type::Joined : Event::Type::Left;
		e.channel = channel;
		e.sender = who;
		e.index = index;
		events.push_back(std::move(e));
		break;
	}
	default:
		// 6, a buddy's status: eqgame keeps a sorted list of them (ChannelManager_UpdateChannelItem)
		// that nothing reads, and hands +0x18, which does nothing. Left out.
		break;
	}
}
