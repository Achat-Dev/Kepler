// SPDX-License-Identifier: AGPL-3.0-or-later
/*
 * Copyright (c) 2026 Lion Schulz
 *
 * This file is part of the compiler for the Kepler programming language, which is licensed under the GNU Affero General Public License version 3 or later.
 * You should have received a copy of the license along with this program.
 * If not, see <https://www.gnu.org/licenses/>
 */

#include "lexer/operator_kind.hpp"
#include "utils/assert.h"
#include "utils/string_pool.hpp"
#include <optional>
#include <unordered_map>

namespace kepler {

    namespace {
        std::unordered_map<StringId, OperatorKind> identifier_id_to_operator_map{
            // -- Mathematical Operators --
            {get_operator_identifier_id(OperatorKind::Plus), OperatorKind::Plus},
            {get_operator_identifier_id(OperatorKind::Minus), OperatorKind::Minus},
            {get_operator_identifier_id(OperatorKind::Multiplication), OperatorKind::Multiplication},
            {get_operator_identifier_id(OperatorKind::Division), OperatorKind::Division},
            {get_operator_identifier_id(OperatorKind::Modulo), OperatorKind::Modulo},
            {get_operator_identifier_id(OperatorKind::LessThan), OperatorKind::LessThan},
            {get_operator_identifier_id(OperatorKind::GreaterThan), OperatorKind::GreaterThan},
            {get_operator_identifier_id(OperatorKind::Equals), OperatorKind::Equals},
            {get_operator_identifier_id(OperatorKind::NotEquals), OperatorKind::NotEquals},
            {get_operator_identifier_id(OperatorKind::LessEquals), OperatorKind::LessEquals},
            {get_operator_identifier_id(OperatorKind::GreaterEquals), OperatorKind::GreaterEquals},

            // -- Logical Operators --
            {get_operator_identifier_id(OperatorKind::LogicAnd), OperatorKind::LogicAnd},
            {get_operator_identifier_id(OperatorKind::LogicOr), OperatorKind::LogicOr},
        };
    }

    StringId get_operator_identifier_id(OperatorKind operator_kind) {
        switch (operator_kind) {
            // -- Mathematical Operators --
            case OperatorKind::Plus:
                return StringPool::get().store("__add");
            case OperatorKind::Minus:
                return StringPool::get().store("__sub");
            case OperatorKind::Multiplication:
                return StringPool::get().store("__mul");
            case OperatorKind::Division:
                return StringPool::get().store("__div");
            case OperatorKind::Modulo:
                return StringPool::get().store("__mod");
            case OperatorKind::LessThan:
                return StringPool::get().store("__less_than");
            case OperatorKind::GreaterThan:
                return StringPool::get().store("__greater_than");
            case OperatorKind::Equals:
                return StringPool::get().store("__equals");
            case OperatorKind::NotEquals:
                return StringPool::get().store("__not_equals");
            case OperatorKind::LessEquals:
                return StringPool::get().store("__less_equals");
            case OperatorKind::GreaterEquals:
                return StringPool::get().store("__greater_equals");

            // -- Logical Operators --
            case OperatorKind::LogicAnd:
                return StringPool::get().store("__and");
            case OperatorKind::LogicOr:
                return StringPool::get().store("__or");
        }
        KPL_ASSERT_UNREACHABLE("Missing operator name id implementation for operator kind '{}'", static_cast<int>(operator_kind));
    }

    std::optional<OperatorKind> get_operator_kind_from_identifier_id(StringId method_identifier_id) {
        KPL_ASSERT_THAT(method_identifier_id != StringId::invalid());
        const auto it = identifier_id_to_operator_map.find(method_identifier_id);
        if (it == identifier_id_to_operator_map.end()) {
            return std::nullopt;
        }
        return it->second;
    }

    bool is_overridable_operator(OperatorKind operator_kind) {
        switch (operator_kind) {
            case OperatorKind::Plus:
            case OperatorKind::Minus:
            case OperatorKind::Multiplication:
            case OperatorKind::Division:
            case OperatorKind::Modulo:
            case OperatorKind::LessThan:
            case OperatorKind::GreaterThan:
            case OperatorKind::Equals:
            case OperatorKind::NotEquals:
            case OperatorKind::LessEquals:
            case OperatorKind::GreaterEquals:
                return true;

            case OperatorKind::LogicAnd:
            case OperatorKind::LogicOr:
                return false;
        }
        KPL_ASSERT_UNREACHABLE("Missing is overloadable operator implementation for operator kind '{}'", static_cast<int>(operator_kind));
    }

    bool is_boolean_operator(OperatorKind operator_kind) {
        switch (operator_kind) {
            case OperatorKind::Plus:
            case OperatorKind::Minus:
            case OperatorKind::Multiplication:
            case OperatorKind::Division:
            case OperatorKind::Modulo:
                return false;

            case OperatorKind::LessThan:
            case OperatorKind::GreaterThan:
            case OperatorKind::Equals:
            case OperatorKind::NotEquals:
            case OperatorKind::LessEquals:
            case OperatorKind::GreaterEquals:
            case OperatorKind::LogicAnd:
            case OperatorKind::LogicOr:
                return true;
        }
        KPL_ASSERT_UNREACHABLE("Missing boolean operator check implementation for operator kind '{}'", operator_kind);
    }

}
