#pragma once

// SHA-256 (FIPS 180-4), fed in pieces: the single player bundle's download is checked against the
// hash singleplayer.ini pins.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

namespace sp
{
	class Sha256
	{
	public:
		Sha256();
		void Update(const void *data, size_t size);
		std::string HexDigest(); // lower case; ends it

	private:
		void Block(const uint8_t *block);
		uint32_t m_state[8];
		uint8_t m_buffer[64];
		size_t m_used = 0;
		uint64_t m_bytes = 0;
	};

	// The file's hash, lower case hex; empty if it can't be read. progress(done, total) is called as
	// it goes and stops it by returning false.
	std::string Sha256File(const std::string &utf8_path, const std::function<bool(uint64_t, uint64_t)> &progress = {});
}
