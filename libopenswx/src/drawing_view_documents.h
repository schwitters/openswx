// SPDX-License-Identifier: MIT
// Copyright (c) 2026 openswx contributors

#pragma once

// drawing_view_documents.h — the files that the views of a drawing show.
//
// Contents/Definition has a list of the documents that the drawing refers to.
// Each view has a component of its model, which refers to one of them. KeyWords
// has file names, too, but is not always up to date.

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "openswx/drawing_geometry.h"

namespace openswx::internal {

/// Reads the documents in the list `moExtObjectList_c`.
///
/// @return The file names without their folders by the numbers of their
/// objects. The last ones are missing if the list cannot be read to its end.
[[nodiscard]] std::map<uint32_t, std::string> ReadExternalDocuments(
    std::span<const uint8_t> definition);

class ViewDocuments {
 public:
  explicit ViewDocuments(std::span<const uint8_t> definition);

  /// @return The name of the file, or nothing if it is not certain.
  [[nodiscard]] std::string FindFile(
      const DrawingViewPlacement& placement) const;

 private:
  /// The model that a section view cuts, with the name of the cut one.
  struct Section {
    uint32_t id = 0;
    std::string name;
  };

  void ReadComponents();
  [[nodiscard]] std::string FileOfComponent(uint32_t id) const;
  [[nodiscard]] std::string FileOfSection(const Section& section) const;

  std::span<const uint8_t> definition_;
  std::map<uint32_t, std::string> documents_;
  /// By the ID of the component. Nothing if the same ID has several files.
  std::map<uint32_t, std::optional<std::string>> components_;
  std::vector<Section> sections_;
};

}  // namespace openswx::internal
