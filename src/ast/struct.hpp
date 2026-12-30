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
#include "diagnostics/source_location.hpp"
#include "type_system/type.hpp"
#include "utils/identifier_path.hpp"
#include "utils/string_pool.hpp"
#include <optional>
#include <utility>
#include <vector>

namespace kepler {

    struct StructNodeMember {
        std::optional<IdentifierPath> type_module_path;
        StringId type_identifier_id;
        TypeId type_id;
        StringId identifier_id;
        SourceLocation type_source_location;
        SourceLocation identifier_source_location;
    };

    struct Struct : TypeNode {
        std::vector<StructNodeMember> members;

        Struct(StringId identifier_id,
            std::vector<StructNodeMember> members,
            LinkageKind linkage_kind,
            SourceLocation source_location,
            SourceLocation linkage_source_location)
            : TypeNode(ASTNodeKind::Struct, identifier_id, linkage_kind, std::move(source_location), std::move(linkage_source_location)),
              members(std::move(members)) {}
    };

}
