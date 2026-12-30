// SPDX-License-Identifier: AGPL-3.0-or-later
/*
 * Copyright (c) 2025 Lion Schulz
 *
 * This file is part of the compiler for the Kepler programming language, which is licensed under the GNU Affero General Public License version 3 or later.
 * You should have received a copy of the license along with this program.
 * If not, see <https://www.gnu.org/licenses/>
 */

#pragma once

#include "ast/ast_node.hpp"
#include "ast/expressions/member_expression.hpp"
#include "diagnostics/source_location.hpp"
#include "semantic_analysis/symbol_id.hpp"
#include "type_system/type.hpp"
#include "type_system/type_table.hpp"
#include "utils/identifier_path.hpp"
#include "utils/string_pool.hpp"
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace kepler {

    struct ParameterData {
        std::optional<IdentifierPath> type_module_path;
        StringId type_identifier_id;
        StringId identifier_id;
        TypeId type_id;
        SymbolId symbol_id;
        SourceLocation type_source_location;
        SourceLocation identifier_source_location;
    };

    using PrototypeIdentifier = std::variant<StringId, MemberFunctionIdentifier>;

    struct Prototype : ASTNode {
        PrototypeIdentifier identifier;
        StringId return_type_identifier_id;
        TypeId return_type_id;
        SymbolId symbol_id;
        std::vector<ParameterData> parameter_data;
        bool is_variadic;
        SourceLocation identifier_source_location;
        SourceLocation variadic_source_location;

        Prototype(StringId return_type_identifier_id,
            PrototypeIdentifier identifier,
            std::vector<ParameterData> parameter_data,
            bool is_variadic,
            SourceLocation type_source_location,
            SourceLocation identifier_source_location,
            SourceLocation variadic_source_location)
            : ASTNode(ASTNodeKind::Prototype, std::move(type_source_location)),
              identifier_source_location(std::move(identifier_source_location)),
              return_type_identifier_id(return_type_identifier_id),
              identifier(std::move(identifier)),
              parameter_data(std::move(parameter_data)),
              is_variadic(is_variadic),
              variadic_source_location(std::move(variadic_source_location)) {}
    };

    StringId get_prototype_identifier_id(const Prototype* prototype);
    StringId get_method_identifier_id_of_prototype(StringId prototype_identifier_id);
    std::string get_prototype_signature(StringId identifier_id,
        const std::vector<TypeId>& parameter_type_ids,
        bool is_variadic,
        TypeTable& type_table);

}
