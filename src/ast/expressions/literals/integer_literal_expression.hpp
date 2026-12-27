// SPDX-License-Identifier: AGPL-3.0-or-later
/*
 * Copyright (c) 2025 Lion Schulz
 *
 * This file is part of the compiler for the Kepler programming language, which is licensed under the GNU Affero General Public License version 3 or later.
 * You should have received a copy of the license along with this program.
 * If not, see <https://www.gnu.org/licenses/>
 */

#pragma once

#include "ast/expressions/expression.hpp"
#include "diagnostics/source_location.hpp"
#include "lexer/integer_format_kind.hpp"
#include "type_system/type.hpp"
#include "utils/string_pool.hpp"
#include <utility>

namespace kepler {

    struct IntegerLiteralExpression : Expression {
        StringId value_id;
        IntegerFormatKind format_kind;
        TypeId target_type_id;

        IntegerLiteralExpression(StringId value_id, IntegerFormatKind format_kind, SourceLocation source_location)
            : Expression(ASTNodeKind::IntegerLiteralExpression, std::move(source_location)), value_id(value_id), format_kind(format_kind) {}
    };

}
