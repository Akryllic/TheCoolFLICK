#pragma once

namespace Utils
{
	inline void SanitizePath(char* dest, const char* source, std::size_t destSize)
	{
		if (!dest || !source || destSize == 0)
			return;

		static const boost::regex kSlashRun("/+|\\\\+");
		static const boost::regex kLeadingSlash("^\\\\+");
		static const boost::regex kAssetPrefix(R"(.*?[^\s]textures\\|^textures\\|.*?[^\s]meshes\\|^meshes\\)", boost::regex::icase);

		std::string path = clib_util::string::tolower(source);

		path = boost::regex_replace(path, kSlashRun, "\\");
		path = boost::regex_replace(path, kLeadingSlash, "");
		path = boost::regex_replace(path, kAssetPrefix, "");

		strncpy_s(dest, destSize, path.c_str(), _TRUNCATE);
	}

	inline std::vector<std::string> GetDirectoryFiles(const fs::path& a_path, const std::string& a_ext = ".ini", bool a_recursive = false, bool a_createIfMissing = false)
	{
		std::vector<std::string> files;
		std::error_code          ec;

		if (!fs::exists(a_path, ec) || ec) {
			if (a_createIfMissing) {
				fs::create_directories(a_path, ec);
				if (ec)
					return files;
			} else {
				return files;
			}
		}

		const std::string lowerExt = clib_util::string::tolower(a_ext);
		const auto        options  = fs::directory_options::skip_permission_denied;

		auto process_entry = [&](const fs::directory_entry& entry) {
			std::error_code entryEc;
			if (entry.is_regular_file(entryEc) && !entryEc) {
				const auto path = entry.path();
				if (lowerExt.empty() || clib_util::string::tolower(path.extension().string()) == lowerExt) {
					files.push_back(path.filename().string());
				}
			}
		};

		if (a_recursive) {
			for (fs::recursive_directory_iterator it(a_path, options, ec), end; !ec && it != end; it.increment(ec)) {
				process_entry(*it);
			}
		} else {
			for (fs::directory_iterator it(a_path, options, ec), end; !ec && it != end; it.increment(ec)) {
				process_entry(*it);
			}
		}

		std::sort(files.begin(), files.end());
		// Erase potential duplicates
		files.erase(std::unique(files.begin(), files.end()), files.end());

		return files;
	}

	inline std::optional<std::string> FindFileRecursive(const fs::path& a_dir, const std::string& a_file)
	{
		std::error_code ec;
		if (!fs::exists(a_dir, ec) || ec)
			return std::nullopt;
		const std::string lowerTarget = clib_util::string::tolower(a_file);
		const auto        options     = fs::directory_options::skip_permission_denied;
		for (fs::recursive_directory_iterator it(a_dir, options, ec), end; !ec && it != end; it.increment(ec)) {
			std::error_code entryEc;
			if (it->is_regular_file(entryEc) && !entryEc &&
				clib_util::string::tolower(it->path().filename().string()) == lowerTarget) {
				return it->path().string();
			}
		}
		return std::nullopt;
	}
}
