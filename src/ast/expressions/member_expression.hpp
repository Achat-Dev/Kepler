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
#include "semantic_analysis/symbol_id.hpp"
#include "type_system/type.hpp"
#include "utils/identifier_path.hpp"
#include "utils/string_pool.hpp"
#include <cstdint>
#include <utility>
#include <variant>
#include <vector>

namespace kepler {

    struct StructMemberAccessData {
        TypeId struct_type_id;
        uint32_t member_index;
    };

    // This struct could theoretically be empty because the member_identifier_id can be accessed via the member_path
    // and the underlying_type_id can be accessed via the member_type_id, but I think this makes the code a bit clearer
    // and more consistent with struct member access
    struct EnumMemberAccessData {
        // Can't directly store the enum value id in here because this value gets set in the name resolution pass
        // while the enum value id gets created in the type check pass
        StringId member_identifier_id;
        TypeId underlying_type_id;
    };

    using MemberAccessData = std::variant<std::monostate, std::vector<StructMemberAccessData>, EnumMemberAccessData>;

    struct MemberFunctionIdentifier {
        StringId type_identifier_id;
        StringId identifier_id;
        SourceLocation type_source_location;
        SourceLocation identifier_source_location;
    };

    struct MemberExpression : Expression {
        IdentifierPath member_path;
        SymbolId object_symbol_id;
        TypeId member_type_id;
        MemberAccessData access_data = std::monostate{};

        MemberExpression(IdentifierPath member_path)
            : Expression(ASTNodeKind::MemberExpression, member_path.source_location), member_path(std::move(member_path)) {}
    };

}
