// SPDX-License-Identifier: AGPL-3.0-or-later
/*
 * Copyright (c) 2026 Lion Schulz
 *
 * This file is part of the compiler for the Kepler programming language, which is licensed under the GNU Affero General Public License version 3 or later.
 * You should have received a copy of the license along with this program.
 * If not, see <https://www.gnu.org/licenses/>
 */

#include "lexer/integer_format_kind.hpp"
#include "utils/assert.hpp"
#include <cstdint>

namespace kepler {

    uint8_t get_integer_format_radix(IntegerFormatKind format_kind) {
        switch (format_kind) {
            case IntegerFormatKind::Decimal:
                return 10;
            case IntegerFormatKind::Binary:
                return 2;
            case IntegerFormatKind::Hexadecimal:
                return 16;
        }
        KPL_ASSERT_UNREACHABLE("Missing get base implementation for integer format kind '{}'", static_cast<int>(format_kind));
    }

}
