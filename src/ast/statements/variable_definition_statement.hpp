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
#include "ast/statements/assignment_statement.hpp"
#include "ast/statements/statement.hpp"
#include "diagnostics/source_location.hpp"
#include "type_system/type.hpp"
#include "utils/identifier_path.hpp"
#include "utils/string_pool.hpp"
#include <optional>
#include <utility>

namespace kepler {

    struct VariableDefinitionStatement : Statement {
        std::optional<IdentifierPath> module_path;
        StringId type_identifier_id;
        StringId identifier_id;
        TypeId type_id;
        AssignmentStatement* assignment_statement;

        VariableDefinitionStatement(std::optional<IdentifierPath> module_path,
            StringId type_identifier_id,
            StringId identifier_id,
            AssignmentStatement* assignment_statement,
            SourceLocation source_location)
            : Statement(ASTNodeKind::VariableDefinitionStatement, std::move(source_location)),
              module_path(std::move(module_path)),
              type_identifier_id(type_identifier_id),
              identifier_id(identifier_id),
              assignment_statement(assignment_statement) {}
    };

}
