// SPDX-License-Identifier: AGPL-3.0-or-later
/*
 * Copyright (c) 2026 Lion Schulz
 *
 * This file is part of the compiler for the Kepler programming language, which is licensed under the GNU Affero General Public License version 3 or later.
 * You should have received a copy of the license along with this program.
 * If not, see <https://www.gnu.org/licenses/>
 */

#include "ast/ast_node.hpp"
#include "utils/assert.h"
#include <llvm/IR/Function.h>

namespace kepler {

    llvm::Function::LinkageTypes get_llvm_linkage_kind(LinkageKind linkage_kind) {
        switch (linkage_kind) {
            case LinkageKind::Intern:
                return llvm::Function::InternalLinkage;
            case LinkageKind::Extern:
            case LinkageKind::Export:
            case LinkageKind::ExportExtern:
                return llvm::Function::ExternalLinkage;
        }

        KPL_ASSERT_UNREACHABLE("Missing llvm linkage type mapping for linkage kind '{}'", static_cast<int>(linkage_kind));
    }

    bool is_extern_linkage_kind(LinkageKind linkage_kind) {
        return linkage_kind == LinkageKind::Extern || linkage_kind == LinkageKind::ExportExtern;
    }

    bool is_export_linkage_kind(LinkageKind linkage_kind) {
        return linkage_kind == LinkageKind::Export || linkage_kind == LinkageKind::ExportExtern;
    }

}
