// SPDX-License-Identifier: AGPL-3.0-or-later
/*
 * Copyright (c) 2026 Lion Schulz
 *
 * This file is part of the compiler for the Kepler programming language, which is licensed under the GNU Affero General Public License version 3 or later.
 * You should have received a copy of the license along with this program.
 * If not, see <https://www.gnu.org/licenses/>
 */

#pragma once

#include "ast/ast_node.hpp"
#include "ast/expressions/literals/integer_literal_expression.hpp"
#include "diagnostics/source_location.hpp"
#include "type_system/type.hpp"
#include "utils/string_pool.hpp"
#include <utility>
#include <vector>

namespace kepler {

    struct EnumNodeMember {
        StringId identifier_id;
        SourceLocation identifier_source_location;
        // TODO: Allow negative values and other values of the same enum
        IntegerLiteralExpression* literal_expression;
    };

    struct Enum : TypeNode {
        StringId underlying_type_identifier_id;
        TypeId underlying_type_id;
        std::vector<EnumNodeMember> members;
        SourceLocation underlying_type_source_location;

        Enum(StringId identifier_id,
            StringId underlying_type_identifier_id,
            std::vector<EnumNodeMember> members,
            LinkageKind linkage_kind,
            SourceLocation source_location,
            SourceLocation underlying_type_source_location,
            SourceLocation linkage_source_location)
            : TypeNode(ASTNodeKind::Enum, identifier_id, linkage_kind, std::move(source_location), std::move(linkage_source_location)),
              underlying_type_identifier_id(underlying_type_identifier_id),
              members(std::move(members)),
              underlying_type_source_location(std::move(underlying_type_source_location)) {}
    };

}
