#pragma once

// Reads a .zip (the single player server bundle): its central directory, stored and deflated
// entries (core's Inflate), zip64 sizes and offsets, each entry's CRC checked. No encryption, no
// multi-disk archives. Paths are UTF-8.

#include <cstdint>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

namespace sp
{
	class ZipReader
	{
	public:
		struct Entry
		{
			std::string name; // as stored, '\' made '/'
			uint64_t compressed = 0, size = 0;
			uint64_t header = 0; // the local header's offset
			uint16_t method = 0, flags = 0;
			uint32_t crc = 0;
			uint16_t made_by = 0;  // the high byte is the host: 3 is Unix
			uint32_t external = 0; // Unix: the file's mode in the high 16 bits
			bool Directory() const { return !name.empty() && name.back() == '/'; }
		};

		bool Open(const std::string &path, std::string &error);
		const std::vector<Entry> &Entries() const { return m_entries; }
		uint64_t TotalSize() const; // every entry, uncompressed

		bool Read(const Entry &entry, std::vector<uint8_t> &out, std::string &error);
		// Everything into `dir` (made if it isn't there). An entry whose path would land outside it
		// (absolute, a drive, "..") fails it. progress(done, total) in uncompressed bytes; returning
		// false stops it (error "cancelled").
		bool ExtractAll(const std::string &dir, const std::function<bool(uint64_t, uint64_t)> &progress, std::string &error);

		// The entry's path under the folder, or empty when it isn't a safe relative one.
		static std::string SafePath(const std::string &name);

	private:
		bool ReadAt(uint64_t offset, void *data, size_t size);
		std::ifstream m_file;
		uint64_t m_file_size = 0;
		std::vector<Entry> m_entries;
	};

	uint32_t Crc32(const uint8_t *data, size_t size, uint32_t crc = 0);
}
