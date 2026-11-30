// Conversions between Qt and standard types.
#pragma once
#include <QString>
#include <filesystem>
#include <string>

namespace ahs::gui {

inline QString qs(const std::string& s) { return QString::fromStdString(s); }
inline QString qs(const std::filesystem::path& p) { return QString::fromStdString(p.string()); }
inline std::filesystem::path to_path(const QString& s) { return s.toStdString(); }

}  // namespace ahs::gui
