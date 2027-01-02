// SPDX-License-Identifier: AGPL-3.0-or-later
/*
 * Copyright (c) 2026 Lion Schulz
 *
 * This file is part of the compiler for the Kepler programming language, which is licensed under the GNU Affero General Public License version 3 or later.
 * You should have received a copy of the license along with this program.
 * If not, see <https://www.gnu.org/licenses/>
 */

#pragma once

#include "utils/assert.hpp"
#include <cstdint>
#include <format>
#include <string>

namespace kepler {

    enum class IntegerFormatKind {
        Decimal,
        Binary,
        Hexadecimal
    };

    uint8_t get_integer_format_radix(IntegerFormatKind format_kind);

}

template <>
struct std::formatter<kepler::IntegerFormatKind> : std::formatter<std::string> {
    auto format(const kepler::IntegerFormatKind& format_kind, std::format_context& ctx) const {
        switch (format_kind) {
            case kepler::IntegerFormatKind::Decimal:
                return std::formatter<std::string>::format("Decimal", ctx);
            case kepler::IntegerFormatKind::Binary:
                return std::formatter<std::string>::format("Binary", ctx);
            case kepler::IntegerFormatKind::Hexadecimal:
                return std::formatter<std::string>::format("Hexadecimal", ctx);
        }
        KPL_ASSERT_UNREACHABLE("Missing format implementation for integer format kind '{}'", static_cast<int>(format_kind));
    }
};
