#pragma once

#include "models.hpp"
#include <string>
#include <vector>
#include <map>

namespace ytm {

class BrowserScanner {
public:
    static std::vector<BrowserInfo> detect_browsers();
    static std::string detect_default_browser_exe();
    static std::string extract_chrome_ext_id(const std::string& source_path);

    static std::vector<ExtensionInfo> scan_extensions(
        const std::vector<BrowserInfo>& browsers,
        const std::vector<std::string>& custom_folders,
        const std::vector<std::string>& enabled_paths,
        const std::map<std::string, std::string>& loaded_ids);

    static bool validate_extension_folder(
        const std::string& folder,
        ExtensionInfo& out_info,
        std::string& out_error);

    static bool stage_extension_clean(
        const std::string& source_folder,
        const std::string& staging_root,
        std::string& out_staged_dir,
        std::string& out_error);
};

} // namespace ytm
