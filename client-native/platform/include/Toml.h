// SPDX-License-Identifier: MIT
#pragma once
// Platform::TomlFile: the small part of TOML the settings need, the same on
// every system. Tables ([name]), key = value with basic strings, integers,
// floats, booleans and one-line arrays. Every entry keeps its value text, so
// keys this program does not know survive a rewrite unchanged.
// Saving is atomic (path.tmp, then rename) and keeps path.bak.
#include <string>
#include <vector>

namespace Platform
{
	class TomlFile
	{
		public:
			struct Entry
			{
				std::string table;	// "" = top level
				std::string key;
				std::string raw;	// value as written in the file (string with quotes)
			};

			enum class LoadResult { Ok, Missing, Broken };

			LoadResult Load(const std::string& path, std::string* error = nullptr);
			bool Save(const std::string& path) const;

			const std::string* FindRaw(const std::string& table, const std::string& key) const;
			bool GetString(const std::string& table, const std::string& key, std::string& out) const;
			bool GetInt(const std::string& table, const std::string& key, long long& out) const;
			bool GetDouble(const std::string& table, const std::string& key, double& out) const;
			bool GetBool(const std::string& table, const std::string& key, bool& out) const;

			void SetRaw(const std::string& table, const std::string& key, const std::string& raw);
			void SetString(const std::string& table, const std::string& key, const std::string& value);
			void SetInt(const std::string& table, const std::string& key, long long value);
			void SetDouble(const std::string& table, const std::string& key, double value);
			void SetBool(const std::string& table, const std::string& key, bool value);

			const std::vector<Entry>& Entries() const { return m_entries; }
			static std::string Quote(const std::string& value);

		private:
			std::vector<Entry> m_entries;	// file order; new keys go to the end of their table
	};
}
