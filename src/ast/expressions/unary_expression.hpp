// SPDX-License-Identifier: AGPL-3.0-or-later
/*
 * Copyright (c) 2026 Lion Schulz
 *
 * This file is part of the compiler for the Kepler programming language, which is licensed under the GNU Affero General Public License version 3 or later.
 * You should have received a copy of the license along with this program.
 * If not, see <https://www.gnu.org/licenses/>
 */

#pragma once

#include "ast/expressions/expression.hpp"
#include "diagnostics/source_location.hpp"
#include "lexer/operator_kind.hpp"
#include "semantic_analysis/symbol_id.hpp"
#include "type_system/type.hpp"
#include <utility>

namespace kepler {

    struct UnaryExpression : Expression {
        UnaryOperatorKind operator_kind;
        Expression* expression;
        TypeId target_type_id;
        SymbolId method_symbol_id;

        UnaryExpression(UnaryOperatorKind operator_kind,
            Expression* expression,
            SourceLocation source_location)
            : Expression(ASTNodeKind::UnaryExpression, std::move(source_location)),
              operator_kind(operator_kind),
              expression(expression) {}
    };

}
