#pragma once

#include <string>
#include "Mcp/Server.h"

/// Multivy's settings (DESIGN.md section 15), in settings.json beside
/// instances.json. The host writes them; the MCP server reads them for every
/// request.
namespace Multivy::Core
{
    struct AppSettings
    {
        /// What the MCP server may do (Settings > AI).
        Mcp::Permissions Mcp;

        Json::Value ToJson() const;
        static AppSettings FromJson(Json::Value const& value);

        /// A missing or broken file is the defaults.
        static AppSettings Load(std::wstring const& path);
        bool Save(std::wstring const& path) const;
    };
}
