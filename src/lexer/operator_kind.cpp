// SPDX-License-Identifier: AGPL-3.0-or-later
/*
 * Copyright (c) 2026 Lion Schulz
 *
 * This file is part of the compiler for the Kepler programming language, which is licensed under the GNU Affero General Public License version 3 or later.
 * You should have received a copy of the license along with this program.
 * If not, see <https://www.gnu.org/licenses/>
 */

#include "lexer/operator_kind.hpp"
#include "utils/assert.hpp"
#include "utils/string_pool.hpp"
#include <optional>
#include <unordered_map>

namespace kepler {

    namespace {
        std::unordered_map<StringId, BinaryOperatorKind> identifier_id_to_binary_operator_map{
            // -- Mathematical Operators --
            {get_operator_identifier_id(BinaryOperatorKind::Plus), BinaryOperatorKind::Plus},
            {get_operator_identifier_id(BinaryOperatorKind::Minus), BinaryOperatorKind::Minus},
            {get_operator_identifier_id(BinaryOperatorKind::Multiplication), BinaryOperatorKind::Multiplication},
            {get_operator_identifier_id(BinaryOperatorKind::Division), BinaryOperatorKind::Division},
            {get_operator_identifier_id(BinaryOperatorKind::Modulo), BinaryOperatorKind::Modulo},
            {get_operator_identifier_id(BinaryOperatorKind::LessThan), BinaryOperatorKind::LessThan},
            {get_operator_identifier_id(BinaryOperatorKind::GreaterThan), BinaryOperatorKind::GreaterThan},
            {get_operator_identifier_id(BinaryOperatorKind::Equals), BinaryOperatorKind::Equals},
            {get_operator_identifier_id(BinaryOperatorKind::NotEquals), BinaryOperatorKind::NotEquals},
            {get_operator_identifier_id(BinaryOperatorKind::LessEquals), BinaryOperatorKind::LessEquals},
            {get_operator_identifier_id(BinaryOperatorKind::GreaterEquals), BinaryOperatorKind::GreaterEquals},

            // -- Logical Operators --
            {get_operator_identifier_id(BinaryOperatorKind::LogicalAnd), BinaryOperatorKind::LogicalAnd},
            {get_operator_identifier_id(BinaryOperatorKind::LogicalOr), BinaryOperatorKind::LogicalOr},
        };

        std::unordered_map<StringId, UnaryOperatorKind> identifier_id_to_unary_operator_map{
            // -- Mathematical Operators --
            {get_operator_identifier_id(UnaryOperatorKind::MathematicalNegation), UnaryOperatorKind::MathematicalNegation},
            {get_operator_identifier_id(UnaryOperatorKind::LogicalNegation), UnaryOperatorKind::LogicalNegation},
        };
    }

    StringId get_operator_identifier_id(UnaryOperatorKind operator_kind) {
        switch (operator_kind) {
            // -- Mathematical Operators --
            case UnaryOperatorKind::MathematicalNegation:
                return StringPool::get().store("__mneg");
            case UnaryOperatorKind::LogicalNegation:
                return StringPool::get().store("__lneg");
        }
        KPL_ASSERT_UNREACHABLE("Missing operator identifier id implementation for unary operator kind '{}'", static_cast<int>(operator_kind));
    }

    StringId get_operator_identifier_id(BinaryOperatorKind operator_kind) {
        switch (operator_kind) {
            // -- Mathematical Operators --
            case BinaryOperatorKind::Plus:
                return StringPool::get().store("__add");
            case BinaryOperatorKind::Minus:
                return StringPool::get().store("__sub");
            case BinaryOperatorKind::Multiplication:
                return StringPool::get().store("__mul");
            case BinaryOperatorKind::Division:
                return StringPool::get().store("__div");
            case BinaryOperatorKind::Modulo:
                return StringPool::get().store("__mod");
            case BinaryOperatorKind::LessThan:
                return StringPool::get().store("__less_than");
            case BinaryOperatorKind::GreaterThan:
                return StringPool::get().store("__greater_than");
            case BinaryOperatorKind::Equals:
                return StringPool::get().store("__equals");
            case BinaryOperatorKind::NotEquals:
                return StringPool::get().store("__not_equals");
            case BinaryOperatorKind::LessEquals:
                return StringPool::get().store("__less_equals");
            case BinaryOperatorKind::GreaterEquals:
                return StringPool::get().store("__greater_equals");

            // -- Logical Operators --
            case BinaryOperatorKind::LogicalAnd:
                return StringPool::get().store("__and");
            case BinaryOperatorKind::LogicalOr:
                return StringPool::get().store("__or");
        }
        KPL_ASSERT_UNREACHABLE("Missing operator identifier id implementation for binary operator kind '{}'", static_cast<int>(operator_kind));
    }

    std::optional<UnaryOperatorKind> get_unary_operator_kind_from_identifier_id(StringId method_identifier_id) {
        KPL_ASSERT_THAT(method_identifier_id != StringId::invalid());
        const auto it = identifier_id_to_unary_operator_map.find(method_identifier_id);
        if (it == identifier_id_to_unary_operator_map.end()) {
            return std::nullopt;
        }
        return it->second;
    }

    std::optional<BinaryOperatorKind> get_binary_operator_kind_from_identifier_id(StringId method_identifier_id) {
        KPL_ASSERT_THAT(method_identifier_id != StringId::invalid());
        const auto it = identifier_id_to_binary_operator_map.find(method_identifier_id);
        if (it == identifier_id_to_binary_operator_map.end()) {
            return std::nullopt;
        }
        return it->second;
    }

    bool is_overridable_operator(UnaryOperatorKind operator_kind) {
        switch (operator_kind) {
            case UnaryOperatorKind::MathematicalNegation:
                return true;
            case UnaryOperatorKind::LogicalNegation:
                return false;
        }
        KPL_ASSERT_UNREACHABLE("Missing is overloadable operator implementation for unary operator kind '{}'", static_cast<int>(operator_kind));
    }

    bool is_overridable_operator(BinaryOperatorKind operator_kind) {
        switch (operator_kind) {
            case BinaryOperatorKind::Plus:
            case BinaryOperatorKind::Minus:
            case BinaryOperatorKind::Multiplication:
            case BinaryOperatorKind::Division:
            case BinaryOperatorKind::Modulo:
            case BinaryOperatorKind::LessThan:
            case BinaryOperatorKind::GreaterThan:
            case BinaryOperatorKind::Equals:
            case BinaryOperatorKind::LessEquals:
            case BinaryOperatorKind::GreaterEquals:
                return true;

            case BinaryOperatorKind::NotEquals:
            case BinaryOperatorKind::LogicalAnd:
            case BinaryOperatorKind::LogicalOr:
                return false;
        }
        KPL_ASSERT_UNREACHABLE("Missing is overloadable operator implementation for binary operator kind '{}'", static_cast<int>(operator_kind));
    }

    bool is_boolean_operator(UnaryOperatorKind operator_kind) {
        switch (operator_kind) {
            case UnaryOperatorKind::MathematicalNegation:
                return false;
            case UnaryOperatorKind::LogicalNegation:
                return true;
        }
        KPL_ASSERT_UNREACHABLE("Missing boolean operator check implementation for unary operator kind '{}'", static_cast<int>(operator_kind));
    }

    bool is_boolean_operator(BinaryOperatorKind operator_kind) {
        switch (operator_kind) {
            case BinaryOperatorKind::Plus:
            case BinaryOperatorKind::Minus:
            case BinaryOperatorKind::Multiplication:
            case BinaryOperatorKind::Division:
            case BinaryOperatorKind::Modulo:
                return false;

            case BinaryOperatorKind::LessThan:
            case BinaryOperatorKind::GreaterThan:
            case BinaryOperatorKind::Equals:
            case BinaryOperatorKind::NotEquals:
            case BinaryOperatorKind::LessEquals:
            case BinaryOperatorKind::GreaterEquals:
            case BinaryOperatorKind::LogicalAnd:
            case BinaryOperatorKind::LogicalOr:
                return true;
        }
        KPL_ASSERT_UNREACHABLE("Missing boolean operator check implementation for binary operator kind '{}'", static_cast<int>(operator_kind));
    }

    BinaryOperatorKind get_underlying_operator_kind(BinaryOperatorKind operator_kind) {
        switch (operator_kind) {
            case BinaryOperatorKind::Plus:
            case BinaryOperatorKind::Minus:
            case BinaryOperatorKind::Multiplication:
            case BinaryOperatorKind::Division:
            case BinaryOperatorKind::Modulo:
            case BinaryOperatorKind::LessThan:
            case BinaryOperatorKind::GreaterThan:
            case BinaryOperatorKind::Equals:
            case BinaryOperatorKind::LessEquals:
            case BinaryOperatorKind::GreaterEquals:
            case BinaryOperatorKind::LogicalAnd:
            case BinaryOperatorKind::LogicalOr:
                return operator_kind;

            case BinaryOperatorKind::NotEquals:
                return BinaryOperatorKind::Equals;
        }
        KPL_ASSERT_UNREACHABLE("Missing get underlying operator kind implementation for binary operator kind '{}'", static_cast<int>(operator_kind));
    }

    BinaryOperatorKind get_binary_operator_kind_from_compound_assignment(CompoundAssignmentKind assignment_kind) {
        switch (assignment_kind) {
            case CompoundAssignmentKind::PlusEquals:
                return BinaryOperatorKind::Plus;
            case CompoundAssignmentKind::MinusEquals:
                return BinaryOperatorKind::Minus;
            case CompoundAssignmentKind::MultiplicationEquals:
                return BinaryOperatorKind::Multiplication;
            case CompoundAssignmentKind::DivisionEquals:
                return BinaryOperatorKind::Division;
            case CompoundAssignmentKind::ModuloEquals:
                return BinaryOperatorKind::Modulo;
        }
        KPL_ASSERT_UNREACHABLE("Missing get binary operator kind of compound assignment implementation for compound assignment kind '{}'",
            static_cast<int>(assignment_kind));
    }

}
