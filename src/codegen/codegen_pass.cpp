// SPDX-License-Identifier: AGPL-3.0-or-later
/*
 * Copyright (c) 2026 Lion Schulz
 *
 * This file is part of the compiler for the Kepler programming language, which is licensed under the GNU Affero General Public License version 3 or later.
 * You should have received a copy of the license along with this program.
 * If not, see <https://www.gnu.org/licenses/>
 */

#include "codegen/codegen_pass.hpp"
#include "ast/abstract_syntax_tree.hpp"
#include "ast/ast_node.hpp"
#include "ast/enum.hpp"
#include "ast/expressions/binary_expression.hpp"
#include "ast/expressions/call_expression.hpp"
#include "ast/expressions/expression.hpp"
#include "ast/expressions/literals/boolean_literal_expression.hpp"
#include "ast/expressions/literals/floating_point_literal_expression.hpp"
#include "ast/expressions/literals/integer_literal_expression.hpp"
#include "ast/expressions/literals/string_literal_expression.hpp"
#include "ast/expressions/member_expression.hpp"
#include "ast/expressions/object_initializer_expression.hpp"
#include "ast/expressions/unary_expression.hpp"
#include "ast/expressions/variable_expression.hpp"
#include "ast/extern.hpp"
#include "ast/function.hpp"
#include "ast/prototype.hpp"
#include "ast/statements/assignment_statement.hpp"
#include "ast/statements/for_statement.hpp"
#include "ast/statements/if_statement.hpp"
#include "ast/statements/return_statement.hpp"
#include "ast/statements/variable_definition_statement.hpp"
#include "ast/struct.hpp"
#include "codegen/optimizer.hpp"
#include "diagnostics/diagnostic.hpp"
#include "diagnostics/diagnostic_sink.hpp"
#include "lexer/integer_format_kind.hpp"
#include "lexer/operator_kind.hpp"
#include "semantic_analysis/module.hpp"
#include "semantic_analysis/symbol.hpp"
#include "semantic_analysis/symbol_id.hpp"
#include "semantic_analysis/symbol_table.hpp"
#include "type_system/type.hpp"
#include "type_system/type_table.hpp"
#include "utils/assert.hpp"
#include "utils/identifier_path.hpp"
#include "utils/log.hpp"
#include "utils/string_pool.hpp"
#include "utils/string_utils.hpp"
#include "llvm/ADT/APFloat.h"
#include "llvm/IR/Instruction.h"
#include <cstddef>
#include <cstdint>
#include <format>
#include <llvm/ADT/APInt.h>
#include <llvm/IR/Argument.h>
#include <llvm/IR/BasicBlock.h>
#include <llvm/IR/Constant.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/DerivedTypes.h>
#include <llvm/IR/Function.h>
#include <llvm/IR/GlobalValue.h>
#include <llvm/IR/GlobalVariable.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Type.h>
#include <llvm/IR/Value.h>
#include <llvm/IR/Verifier.h>
#include <llvm/Support/Casting.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Target/TargetMachine.h>
#include <llvm/Transforms/Utils/BasicBlockUtils.h>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace kepler {

    // clang-format off
    CodegenPass::CodegenPass(DiagnosticSink& diagnostic_sink,
        SymbolTable& symbol_table,
        TypeTable& type_table,
        llvm::LLVMContext& context,
        llvm::TargetMachine* target_machine,
        OptimizationLevel optimization_level)
        : diagnostic_sink(diagnostic_sink),
          symbol_table(symbol_table),
          type_table(type_table),
          target_machine(target_machine),
          optimization_level(optimization_level),
          context(context),
          builder(context)
    {
        // clang-format on
        llvm_types.emplace(get_builtin_type_id(TypeKind::Void), get_builtin_llvm_type(TypeKind::Void, context));
        llvm_types.emplace(get_builtin_type_id(TypeKind::Bool), get_builtin_llvm_type(TypeKind::Bool, context));
        llvm_types.emplace(get_builtin_type_id(TypeKind::String), get_builtin_llvm_type(TypeKind::String, context));
        llvm_types.emplace(get_builtin_type_id(TypeKind::I8), get_builtin_llvm_type(TypeKind::I8, context));
        llvm_types.emplace(get_builtin_type_id(TypeKind::I16), get_builtin_llvm_type(TypeKind::I16, context));
        llvm_types.emplace(get_builtin_type_id(TypeKind::I32), get_builtin_llvm_type(TypeKind::I32, context));
        llvm_types.emplace(get_builtin_type_id(TypeKind::I64), get_builtin_llvm_type(TypeKind::I64, context));
        llvm_types.emplace(get_builtin_type_id(TypeKind::U8), get_builtin_llvm_type(TypeKind::U8, context));
        llvm_types.emplace(get_builtin_type_id(TypeKind::U16), get_builtin_llvm_type(TypeKind::U16, context));
        llvm_types.emplace(get_builtin_type_id(TypeKind::U32), get_builtin_llvm_type(TypeKind::U32, context));
        llvm_types.emplace(get_builtin_type_id(TypeKind::U64), get_builtin_llvm_type(TypeKind::U64, context));
        llvm_types.emplace(get_builtin_type_id(TypeKind::F32), get_builtin_llvm_type(TypeKind::F32, context));
        llvm_types.emplace(get_builtin_type_id(TypeKind::F64), get_builtin_llvm_type(TypeKind::F64, context));
    }

    std::optional<std::vector<std::unique_ptr<llvm::Module>>> CodegenPass::run(std::vector<AbstractSyntaxTree>& asts) {
        KPL_ASSERT_THAT(!asts.empty());
        std::unordered_map<ModuleId, std::unique_ptr<llvm::Module>> llvm_modules;
        // Forward declare prototypes
        for (const AbstractSyntaxTree& ast : asts) {
            KPL_ASSERT_THAT(ast.module_statement->module_id != ModuleId::invalid());
            const auto it = llvm_modules.find(ast.module_statement->module_id);
            if (it != llvm_modules.end()) {
                current_llvm_module = it->second.get();
            } else {
                std::string module_identifier = get_full_identifier_from_path(ast.module_statement->module_path);
                str_replace_all(module_identifier, "::", "_");
                const auto [it, emplaced] = llvm_modules.emplace(ast.module_statement->module_id,
                    std::make_unique<llvm::Module>(module_identifier, context));
                KPL_ASSERT_THAT(emplaced);
                current_llvm_module = it->second.get();
            }
            forward_declare_types(ast.type_nodes);
            forward_declare_prototypes(ast.top_level_nodes);
        }
        current_llvm_module = nullptr;

        // Create struct bodies
        for (const AbstractSyntaxTree& ast : asts) {
            KPL_ASSERT_THAT(llvm_modules.contains(ast.module_statement->module_id));
            current_llvm_module = llvm_modules[ast.module_statement->module_id].get();
            codegen_type_bodies(ast.type_nodes);
        }

        // Code generation
        for (AbstractSyntaxTree& ast : asts) {
            KPL_ASSERT_THAT(llvm_modules.contains(ast.module_statement->module_id));
            current_llvm_module = llvm_modules[ast.module_statement->module_id].get();
            codegen_nodes(ast.top_level_nodes);

            // Clean up ast after code generation
            ast.allocator.free();
        }
        current_llvm_module = nullptr;

        // IR checking and optimization
        for (auto& [identifier_id, module] : llvm_modules) {
            KPL_ASSERT_NOT_NULLPTR(module);
            // Check ir for errors
            std::string error;
            llvm::raw_string_ostream raw_string_ostream(error);
            bool is_invalid_function = llvm::verifyModule(*module, &raw_string_ostream);
            raw_string_ostream.flush();
            if (is_invalid_function) {
                log::error("Invalid llvm function ir:\n{}", error);
                module->print(llvm::errs(), nullptr);
                return std::nullopt;
            }

            // Optimize module
            // It's important for optimization to set the data layout before running the optimizer
            KPL_ASSERT_NOT_NULLPTR(target_machine);
            module->setTargetTriple(target_machine->getTargetTriple());
            module->setDataLayout(target_machine->createDataLayout());
            optimize_module(module, optimization_level);
        }

        std::vector<std::unique_ptr<llvm::Module>> result;
        result.reserve(llvm_modules.size());
        for (auto& [identifier_id, module] : llvm_modules) {
            result.push_back(std::move(module));
        }
        llvm_modules.clear();
        return result;
    }

    void CodegenPass::open_scope() {
        symbol_id_scopes.push_back({});
    }

    void CodegenPass::close_scope() {
        KPL_ASSERT_THAT(!symbol_id_scopes.empty());
        const std::vector<SymbolId>& symbol_ids_to_remove = symbol_id_scopes.back();
        for (SymbolId symbol_id : symbol_ids_to_remove) {
            KPL_ASSERT_THAT(symbol_id != SymbolId::invalid());
            llvm_values.erase(symbol_id);
        }
        symbol_id_scopes.pop_back();
    }

    StringId CodegenPass::create_mangled_identifier(StringId identifier_id) const {
        KPL_ASSERT_NOT_NULLPTR(current_llvm_module);
        KPL_ASSERT_THAT(identifier_id != StringId::invalid());
        const std::string& module_identifier = current_llvm_module->getModuleIdentifier();
        const std::string& identifier = StringPool::get().lookup(identifier_id);
        const std::string mangled_name = std::format("kpl_{}{}{}{}", module_identifier.size(), module_identifier, identifier.size(), identifier);
        return StringPool::get().store(mangled_name);
    }

    StringId CodegenPass::create_mangled_identifier(StringId prototype_identifier_id, const std::vector<TypeId>& parameter_type_ids, bool is_variadic) const {
        KPL_ASSERT_NOT_NULLPTR(current_llvm_module);
        KPL_ASSERT_THAT(prototype_identifier_id != StringId::invalid());
        const std::string& module_identifier = current_llvm_module->getModuleIdentifier();
        const std::string& identifier = StringPool::get().lookup(prototype_identifier_id);
        std::string mangled_name = std::format("kpl_{}{}{}{}", module_identifier.size(), module_identifier, identifier.size(), identifier);
        if (!parameter_type_ids.empty()) {
            mangled_name += '_';
        }
        for (TypeId parameter_type_id : parameter_type_ids) {
            KPL_ASSERT_THAT(parameter_type_id != TypeId::invalid());
            const Type* parameter_type = type_table.lookup(parameter_type_id);
            const std::string& parameter_identifier = StringPool::get().lookup(parameter_type->identifier_id);
            mangled_name += parameter_identifier;
        }
        if (is_variadic) {
            constexpr char variadic_identifier[] = "_variadic";
            mangled_name += variadic_identifier;
        }
        return StringPool::get().store(mangled_name);
    }

    bool CodegenPass::is_main_method(const Prototype* prototype) const {
        KPL_ASSERT_NOT_NULLPTR(prototype);
        KPL_ASSERT_THAT(prototype->return_type_id != TypeId::invalid());
        bool is_named_main = false;
        if (std::holds_alternative<StringId>(prototype->identifier)) {
            is_named_main = StringPool::get().lookup(std::get<StringId>(prototype->identifier)) == "main";
        }
        const bool returns_i32 = prototype->return_type_id == get_builtin_type_id(TypeKind::I32);
        const bool has_no_parameters = prototype->parameter_data.size() == 0;
        return is_named_main && returns_i32 && has_no_parameters;
    }

    llvm::Type* CodegenPass::get_llvm_type(TypeId type_id) {
        KPL_ASSERT_THAT(type_id != TypeId::invalid());
        KPL_ASSERT_THAT(llvm_types.contains(type_id));
        return llvm_types[type_id];
    }

    void CodegenPass::forward_declare_types(const std::vector<TypeNode*>& type_nodes) {
        for (const TypeNode* type_node : type_nodes) {
            KPL_ASSERT_NOT_NULLPTR(type_node);
            KPL_ASSERT_THAT(type_node->identifier_id != StringId::invalid());
            KPL_ASSERT_THAT(type_node->type_id != TypeId::invalid());
            KPL_ASSERT_THAT(type_node->node_kind != ASTNodeKind::Poison);
            switch (type_node->node_kind) {
                case ASTNodeKind::Struct:
                    forward_declare_struct(static_cast<const Struct*>(type_node));
                    break;
                case ASTNodeKind::Enum:
                    forward_declare_enum(static_cast<const Enum*>(type_node));
                    break;
                default:
                    KPL_ASSERT_UNREACHABLE("Cannot forward declare type with node kind '{}'", static_cast<int>(type_node->node_kind));
            }
        }
    }

    void CodegenPass::forward_declare_struct(const Struct* struct_node) {
        KPL_ASSERT_NOT_NULLPTR(struct_node);
        KPL_ASSERT_THAT(struct_node->identifier_id != StringId::invalid());
        KPL_ASSERT_THAT(struct_node->type_id != TypeId::invalid());
        KPL_ASSERT_THAT(struct_node->node_kind != ASTNodeKind::Poison);
        const StringId mangled_identifier_id = create_mangled_identifier(struct_node->identifier_id);
        llvm::StructType* llvm_type = llvm::StructType::create(context, StringPool::get().lookup(mangled_identifier_id));
        KPL_ASSERT_THAT(!llvm_types.contains(struct_node->type_id));
        const auto [it, emplaced] = llvm_types.emplace(struct_node->type_id, llvm_type);
        KPL_ASSERT_THAT(emplaced);
    }

    void CodegenPass::forward_declare_enum(const Enum* enum_node) {
        KPL_ASSERT_NOT_NULLPTR(enum_node);
        KPL_ASSERT_THAT(enum_node->type_id != TypeId::invalid());
        KPL_ASSERT_THAT(enum_node->underlying_type_id != TypeId::invalid());
        KPL_ASSERT_THAT(enum_node->node_kind != ASTNodeKind::Poison);
        KPL_ASSERT_THAT(is_builtin_type(type_table.lookup(enum_node->underlying_type_id)));
        KPL_ASSERT_THAT(is_integer_type(type_table.lookup(enum_node->underlying_type_id)));
        KPL_ASSERT_THAT(!llvm_types.contains(enum_node->type_id));
        const auto [it, emplaced] = llvm_types.emplace(enum_node->type_id, get_llvm_type(enum_node->underlying_type_id));
        KPL_ASSERT_THAT(emplaced);
    }

    void CodegenPass::forward_declare_prototypes(const std::vector<ASTNode*>& nodes) {
        for (const ASTNode* node : nodes) {
            KPL_ASSERT_NOT_NULLPTR(node);
            KPL_ASSERT_THAT(node->node_kind != ASTNodeKind::Poison);
            switch (node->node_kind) {
                case ASTNodeKind::Extern: {
                    const Extern* ext = static_cast<const Extern*>(node);
                    KPL_ASSERT_NOT_NULLPTR(ext->prototype);
                    forward_declare_prototype(ext->prototype, ext->linkage_kind, true);
                    break;
                }
                case ASTNodeKind::Function: {
                    const Function* function = static_cast<const Function*>(node);
                    KPL_ASSERT_NOT_NULLPTR(function->prototype);
                    forward_declare_prototype(function->prototype, function->linkage_kind, false);
                    break;
                }
                default:
                    KPL_ASSERT_UNREACHABLE("Invalid ast node kind on top level during prototype forward declaration");
            }
        }
    }

    void CodegenPass::forward_declare_prototype(const Prototype* prototype, LinkageKind linkage_kind, bool is_extern) {
        KPL_ASSERT_NOT_NULLPTR(prototype);
        KPL_ASSERT_THAT(prototype->return_type_id != TypeId::invalid());
        KPL_ASSERT_THAT(prototype->symbol_id != SymbolId::invalid());
        KPL_ASSERT_THAT(prototype->node_kind != ASTNodeKind::Poison);

        std::vector<llvm::Type*> parameter_types;
        for (const ParameterData& parameter_data : prototype->parameter_data) {
            KPL_ASSERT_THAT(parameter_data.type_id != TypeId::invalid());
            parameter_types.push_back(get_llvm_type(parameter_data.type_id));
        }

        StringId identifier_id = get_prototype_identifier_id(prototype);
        if (is_main_method(prototype)) {
            // No name mangling, force external linkage
            if (main_method_found) {
                diagnostic_sink.report(DiagnosticCode::MultipleMainMethods,
                    "'main' method is already defined and can only be defined once",
                    prototype->source_location);
            }
            linkage_kind = LinkageKind::Extern;
            main_method_found = true;
        } else {
            // Only mangle name if it's not an extern
            if (!is_extern) {
                Symbol* symbol = symbol_table.lookup(prototype->symbol_id);
                KPL_ASSERT_THAT(symbol->get_symbol_kind() == SymbolKind::Prototype);
                PrototypeSymbol* prototype_symbol = static_cast<PrototypeSymbol*>(symbol);
                identifier_id = create_mangled_identifier(identifier_id, prototype_symbol->parameter_type_ids, prototype_symbol->is_variadic);
                prototype_symbol->mangled_identifier_id = identifier_id;
            }
        }

        const std::string& prototype_name = StringPool::get().lookup(identifier_id);
        llvm::FunctionType* function_type = llvm::FunctionType::get(get_llvm_type(prototype->return_type_id), parameter_types, prototype->is_variadic);
        llvm::Function* function = llvm::Function::Create(function_type, get_llvm_linkage_kind(linkage_kind), prototype_name, *current_llvm_module);

#ifndef NDEBUG
        unsigned int index = 0;
        for (llvm::Argument& arg : function->args()) {
            const std::string& parameter_name = StringPool::get().lookup(prototype->parameter_data[index].identifier_id);
            arg.setName(parameter_name);
        }
#endif

        KPL_ASSERT_THAT(!llvm_values.contains(prototype->symbol_id));
        llvm_values[prototype->symbol_id] = function;
    }

    void CodegenPass::codegen_type_bodies(const std::vector<TypeNode*>& type_nodes) {
        for (const TypeNode* type_node : type_nodes) {
            KPL_ASSERT_NOT_NULLPTR(type_node);
            KPL_ASSERT_THAT(type_node->node_kind != ASTNodeKind::Poison);
            switch (type_node->node_kind) {
                case ASTNodeKind::Struct:
                    codegen_struct_body(static_cast<const Struct*>(type_node));
                    break;
                case ASTNodeKind::Enum:
                    break;
                default:
                    KPL_ASSERT_UNREACHABLE("Cannot codegen type bodies for node kind '{}'", static_cast<int>(type_node->node_kind));
            }
        }
    }

    void CodegenPass::codegen_struct_body(const Struct* struct_node) {
        KPL_ASSERT_NOT_NULLPTR(struct_node);
        KPL_ASSERT_THAT(struct_node->node_kind != ASTNodeKind::Poison);
        std::vector<llvm::Type*> member_types;
        member_types.reserve(struct_node->members.size());
        for (const StructNodeMember& member : struct_node->members) {
            KPL_ASSERT_THAT(member.type_id != TypeId::invalid());
            member_types.push_back(get_llvm_type(member.type_id));
        }

        KPL_ASSERT_THAT(struct_node->type_id != TypeId::invalid());
        llvm::Type* llvm_type = get_llvm_type(struct_node->type_id);
        KPL_ASSERT_THAT(llvm::isa<llvm::StructType>(llvm_type));
        llvm::StructType* llvm_struct_type = llvm::cast<llvm::StructType>(llvm_type);
        llvm_struct_type->setBody(member_types, false);
    }

    void CodegenPass::codegen_nodes(const std::vector<ASTNode*>& nodes) {
        for (const ASTNode* node : nodes) {
            KPL_ASSERT_NOT_NULLPTR(node);
            CodegenResult codegen_result = codegen_node(node);
            if (codegen_result.returns) {
                break;
            }
        }
    }

    CodegenResult CodegenPass::codegen_node(const ASTNode* node) {
        KPL_ASSERT_NOT_NULLPTR(node);
        switch (node->node_kind) {
            case ASTNodeKind::Poison:
            case ASTNodeKind::Struct:
            case ASTNodeKind::Enum:
            case ASTNodeKind::Prototype:
            case ASTNodeKind::ImportStatement:
            case ASTNodeKind::ModuleStatement:
                KPL_ASSERT_UNREACHABLE("Cannot codegen a node kind '{}' as part of the top level nodes", node->node_kind);

            case ASTNodeKind::Extern:
                return {.llvm_value = nullptr, .returns = false};
            case ASTNodeKind::Function:
                codegen_function(static_cast<const Function*>(node));
                return {.llvm_value = nullptr, .returns = false};
            case ASTNodeKind::AssignmentStatement:
                return codegen_assignment_statement(static_cast<const AssignmentStatement*>(node));
            case ASTNodeKind::ForStatement:
                return codegen_for_statement(static_cast<const ForStatement*>(node));
            case ASTNodeKind::IfStatement:
                return codegen_if_statement(static_cast<const IfStatement*>(node));
            case ASTNodeKind::ReturnStatement:
                return codegen_return_statement(static_cast<const ReturnStatement*>(node));
            case ASTNodeKind::VariableDefinitionStatement:
                return codegen_variable_definition_statement(static_cast<const VariableDefinitionStatement*>(node));
            case ASTNodeKind::BooleanLiteralExpression:
                return codegen_boolean_literal_expression(static_cast<const BooleanLiteralExpression*>(node));
            case ASTNodeKind::FloatingPointLiteralExpression:
                return codegen_floating_point_literal_expression(static_cast<const FloatingPointLiteralExpression*>(node));
            case ASTNodeKind::IntegerLiteralExpression:
                return codegen_integer_literal_expression(static_cast<const IntegerLiteralExpression*>(node));
            case ASTNodeKind::StringLiteralExpression:
                return codegen_string_literal_expression(static_cast<const StringLiteralExpression*>(node));
            case ASTNodeKind::BinaryExpression:
                return codegen_binary_expression(static_cast<const BinaryExpression*>(node));
            case ASTNodeKind::CallExpression:
                return codegen_call_expression(static_cast<const CallExpression*>(node));
            case ASTNodeKind::UnaryExpression:
                return codegen_unary_expression(static_cast<const UnaryExpression*>(node));
            case ASTNodeKind::MemberExpression:
                return codegen_member_expression(static_cast<const MemberExpression*>(node));
            case ASTNodeKind::ObjectInitializerExpression:
                return codegen_object_initializer_expression(static_cast<const ObjectInitializerExpression*>(node));
            case ASTNodeKind::VariableExpression:
                return codegen_variable_expression(static_cast<const VariableExpression*>(node));
        }
        KPL_ASSERT_UNREACHABLE("Missing codegen implementation for node kind '{}'", node->node_kind);
    }

    void CodegenPass::codegen_function(const Function* function) {
        KPL_ASSERT_NOT_NULLPTR(function);
        KPL_ASSERT_NOT_NULLPTR(function->prototype);
        KPL_ASSERT_THAT(function->prototype->symbol_id != SymbolId::invalid());
        KPL_ASSERT_THAT(function->node_kind != ASTNodeKind::Poison);
        KPL_ASSERT_THAT(llvm_values.contains(function->prototype->symbol_id));

        // Create entry block
        llvm::Function* llvm_function = static_cast<llvm::Function*>(llvm_values[function->prototype->symbol_id]);
        llvm::BasicBlock* entry_block = llvm::BasicBlock::Create(context, "entry", llvm_function);
        builder.SetInsertPoint(entry_block);

        // Create allocas for function parameters
        open_scope();
        int index = 0;
        for (llvm::Argument& arg : llvm_function->args()) {
            llvm::AllocaInst* alloca = create_entry_block_alloca(llvm_function, arg.getType());
            builder.CreateStore(&arg, alloca);

            SymbolId parameter_symbol_id = function->prototype->parameter_data[index].symbol_id;
            KPL_ASSERT_THAT(parameter_symbol_id != SymbolId::invalid());
            KPL_ASSERT_THAT(!llvm_values.contains(parameter_symbol_id));
            llvm_values[parameter_symbol_id] = alloca;
            index++;
        }

        // Codegen the body
        codegen_nodes(function->body.nodes);
        close_scope();

        // Create implicit return for void methods
        if (!function->body.contains_return && function->prototype->return_type_id == get_builtin_type_id(TypeKind::Void)) {
            const llvm::Instruction* terminator = builder.GetInsertBlock()->getTerminator();
            if (terminator != nullptr) {
                KPL_ASSERT_THAT(!terminator->isTerminator(),
                    "If body of void function doesn't contain a return statement, the generated ir isn't allowed to have a terminator after code generation");
            }
            builder.CreateRetVoid();
        }

        // Right now the only unreachable blocks are created by for and if statements
        // The codegen methods for these two already remove unreachable blocks, so there is no need to call EliminateUnreachableBlocks
        // If it ever becomes necessary to call the method, this is the place to do so
        // llvm::EliminateUnreachableBlocks(*llvm_function);
        builder.ClearInsertionPoint();
    }

    llvm::AllocaInst* CodegenPass::create_entry_block_alloca(llvm::Function* function, llvm::Type* type) {
        KPL_ASSERT_NOT_NULLPTR(function);
        KPL_ASSERT_THAT(!function->empty(), "LLVM Function must have an entry block to create an entry block alloca");
        KPL_ASSERT_NOT_NULLPTR(type);
        llvm::IRBuilder<> tmp_builder(&function->getEntryBlock(), function->getEntryBlock().begin());
        return tmp_builder.CreateAlloca(type);
    }

    CodegenResult CodegenPass::codegen_assignment_statement(const AssignmentStatement* statement) {
        KPL_ASSERT_NOT_NULLPTR(statement);
        KPL_ASSERT_NOT_NULLPTR(statement->value_expression);
        KPL_ASSERT_THAT(statement->node_kind != ASTNodeKind::Poison);

        llvm::Value* target_ptr = std::visit(
            [this](const auto& expression) -> llvm::Value* {
                KPL_ASSERT_NOT_NULLPTR(expression);
                using ValueType = std::decay_t<decltype(expression)>;
                if constexpr (std::is_same_v<ValueType, MemberExpression*>) {
                    KPL_ASSERT_NOT_NULLPTR(expression);
                    KPL_ASSERT_THAT(std::holds_alternative<std::vector<StructMemberAccessData>>(expression->access_data));
                    KPL_ASSERT_THAT(expression->object_symbol_id != SymbolId::invalid());
                    KPL_ASSERT_THAT(expression->node_kind != ASTNodeKind::Poison);
                    KPL_ASSERT_THAT(llvm_values.contains(expression->object_symbol_id));
                    KPL_ASSERT_THAT(llvm::isa<llvm::AllocaInst>(llvm_values[expression->object_symbol_id]));
                    llvm::Value* gep = llvm_values[expression->object_symbol_id];
                    for (const StructMemberAccessData& access_data : std::get<std::vector<StructMemberAccessData>>(expression->access_data)) {
                        KPL_ASSERT_THAT(access_data.struct_type_id != TypeId::invalid());
                        llvm::Type* llvm_type = get_llvm_type(access_data.struct_type_id);
                        KPL_ASSERT_THAT(llvm::isa<llvm::StructType>(llvm_type));
                        llvm::StructType* llvm_struct_type = llvm::cast<llvm::StructType>(llvm_type);
                        gep = builder.CreateStructGEP(llvm_struct_type, gep, access_data.member_index);
                    }
                    return gep;
                } else if constexpr (std::is_same_v<ValueType, VariableExpression*>) {
                    KPL_ASSERT_THAT(expression->symbol_id != SymbolId::invalid());
                    KPL_ASSERT_THAT(llvm_values.contains(expression->symbol_id));
                    KPL_ASSERT_THAT(llvm::isa<llvm::AllocaInst>(llvm_values[expression->symbol_id]));
                    return llvm_values[expression->symbol_id];
                }
                KPL_ASSERT_UNREACHABLE("Missing visit implementation for AssignmentTargetExpression '{}'", typeid(expression).name());
            },
            statement->assignment_target_expression);

        KPL_ASSERT_NOT_NULLPTR(target_ptr);
        const CodegenResult codegen_result = codegen_node(statement->value_expression);
        KPL_ASSERT_NOT_NULLPTR(codegen_result.llvm_value);
        builder.CreateStore(codegen_result.llvm_value, target_ptr);
        return {.llvm_value = nullptr, .returns = false};
    }

    CodegenResult CodegenPass::codegen_for_statement(const ForStatement* statement) {
        KPL_ASSERT_NOT_NULLPTR(statement);
        KPL_ASSERT_NOT_NULLPTR(statement->loop_variable_definition);
        KPL_ASSERT_NOT_NULLPTR(statement->end_value);
        KPL_ASSERT_THAT(statement->node_kind != ASTNodeKind::Poison);

        open_scope();
        const CodegenResult variable_cr = codegen_variable_definition_statement(statement->loop_variable_definition);
        KPL_ASSERT_NOT_NULLPTR(variable_cr.llvm_value);
        KPL_ASSERT_THAT(llvm::isa<llvm::AllocaInst>(variable_cr.llvm_value));
        const CodegenResult end_cr = codegen_node(statement->end_value);
        KPL_ASSERT_NOT_NULLPTR(end_cr.llvm_value);

        // Codegen step value
        const TypeId loop_variable_type_id = statement->loop_variable_definition->type_id;
        KPL_ASSERT_THAT(loop_variable_type_id != TypeId::invalid());
        const Type* loop_variable_type = type_table.lookup(loop_variable_type_id);
        llvm::Type* variable_type = get_llvm_type(loop_variable_type_id);
        llvm::Value* step_value = nullptr;
        if (statement->step_value == nullptr) {
            // Step is implicit, so make it:
            // 1 if start <= end
            // -1 if start > end
            llvm::Value* variable_load = builder.CreateLoad(variable_type, variable_cr.llvm_value);
            llvm::Value* start_le_end = builder.CreateICmpSLE(variable_load, end_cr.llvm_value);
            step_value = builder.CreateSelect(start_le_end,
                llvm::ConstantInt::get(variable_type, 1),
                llvm::ConstantInt::getSigned(variable_type, -1));
        } else {
            const CodegenResult step_cr = codegen_node(statement->step_value);
            KPL_ASSERT_NOT_NULLPTR(step_cr.llvm_value);
            step_value = step_cr.llvm_value;
        }
        KPL_ASSERT_NOT_NULLPTR(step_value);

        // Prepare BasicBlocks
        llvm::Function* llvm_function = builder.GetInsertBlock()->getParent();
        KPL_ASSERT_NOT_NULLPTR(llvm_function);
        llvm::BasicBlock* header_block = llvm::BasicBlock::Create(context, "loop_header", llvm_function);
        llvm::BasicBlock* body_block = llvm::BasicBlock::Create(context, "loop_body", llvm_function);
        llvm::BasicBlock* increment_block = llvm::BasicBlock::Create(context, "loop_increment", llvm_function);
        llvm::BasicBlock* after_block = llvm::BasicBlock::Create(context, "after_loop", llvm_function);
        builder.CreateBr(header_block);
        builder.SetInsertPoint(header_block);

        // Codegen header
        if (statement->body.contains_return) {
            builder.CreateBr(body_block);
        } else {
            llvm::Value* variable_load = builder.CreateLoad(variable_type, variable_cr.llvm_value);
            llvm::Value* loop_condition = builder.CreateICmpEQ(variable_load, end_cr.llvm_value);
            builder.CreateCondBr(loop_condition, after_block, body_block);
        }
        builder.SetInsertPoint(body_block);

        // Codegen body
        codegen_nodes(statement->body.nodes);
        if (statement->body.contains_return) {
            increment_block->eraseFromParent();
            after_block->eraseFromParent();
            close_scope();
            return {.llvm_value = nullptr, .returns = true};
        }
        builder.CreateBr(increment_block);
        builder.SetInsertPoint(increment_block);

        // Codegen increment
        llvm::Value* variable_load = builder.CreateLoad(variable_type, variable_cr.llvm_value);
        llvm::Value* incremented_variable_value = create_add(variable_load, step_value, loop_variable_type);
        builder.CreateStore(incremented_variable_value, variable_cr.llvm_value);
        builder.CreateBr(header_block);

        builder.SetInsertPoint(after_block);
        close_scope();
        return {.llvm_value = nullptr, .returns = false};
    }

    CodegenResult CodegenPass::codegen_if_statement(const IfStatement* statement) {
        KPL_ASSERT_NOT_NULLPTR(statement);
        KPL_ASSERT_NOT_NULLPTR(statement->condition);
        KPL_ASSERT_THAT(statement->node_kind != ASTNodeKind::Poison);
        const CodegenResult condition_cr = codegen_node(statement->condition);
        KPL_ASSERT_NOT_NULLPTR(condition_cr.llvm_value);

        // Prepare BasicBlocks
        llvm::Function* llvm_function = builder.GetInsertBlock()->getParent();
        KPL_ASSERT_NOT_NULLPTR(llvm_function);
        llvm::BasicBlock* if_block = llvm::BasicBlock::Create(context, "if_body", llvm_function);
        llvm::BasicBlock* else_block = llvm::BasicBlock::Create(context, "else_body", llvm_function);
        llvm::BasicBlock* after_block = llvm::BasicBlock::Create(context, "after_if", llvm_function);
        builder.CreateCondBr(condition_cr.llvm_value, if_block, else_block);

        // Codegen 'if' body
        open_scope();
        builder.SetInsertPoint(if_block);
        codegen_nodes(statement->if_body.nodes);
        if (!statement->if_body.contains_return) {
            builder.CreateBr(after_block);
        }
        builder.SetInsertPoint(else_block);
        close_scope();

        // Codegen 'else' body
        open_scope();
        codegen_nodes(statement->else_body.nodes);
        if (!statement->else_body.contains_return) {
            builder.CreateBr(after_block);
        }
        close_scope();

        const bool returns = statement->if_body.contains_return && statement->else_body.contains_return;
        if (returns) {
            after_block->eraseFromParent();
        } else {
            builder.SetInsertPoint(after_block);
        }
        return {.llvm_value = nullptr, .returns = returns};
    }

    CodegenResult CodegenPass::codegen_return_statement(const ReturnStatement* statement) {
        KPL_ASSERT_NOT_NULLPTR(statement);
        KPL_ASSERT_THAT(statement->node_kind != ASTNodeKind::Poison);
        if (statement->expression == nullptr) {
            llvm::ReturnInst* return_inst = builder.CreateRetVoid();
            return {.llvm_value = return_inst, .returns = true};
        } else {
            const CodegenResult codegen_result = codegen_node(statement->expression);
            KPL_ASSERT_NOT_NULLPTR(codegen_result.llvm_value);
            llvm::ReturnInst* return_inst = builder.CreateRet(codegen_result.llvm_value);
            return {.llvm_value = return_inst, .returns = true};
        }
    }

    CodegenResult CodegenPass::codegen_variable_definition_statement(const VariableDefinitionStatement* statement) {
        KPL_ASSERT_NOT_NULLPTR(statement);
        KPL_ASSERT_NOT_NULLPTR(statement->assignment_statement);
        KPL_ASSERT_THAT(statement->type_id != TypeId::invalid());
        KPL_ASSERT_THAT(statement->node_kind != ASTNodeKind::Poison);

        const AssignmentTargetExpression& assignment_target_expression = statement->assignment_statement->assignment_target_expression;
        KPL_ASSERT_THAT(std::holds_alternative<VariableExpression*>(assignment_target_expression));
        const VariableExpression* variable_expression = std::get<VariableExpression*>(assignment_target_expression);

        llvm::Function* llvm_function = builder.GetInsertBlock()->getParent();
        KPL_ASSERT_NOT_NULLPTR(llvm_function);
        llvm::AllocaInst* alloca = create_entry_block_alloca(llvm_function, get_llvm_type(statement->type_id));

        SymbolId variable_symbol_id = variable_expression->symbol_id;
        KPL_ASSERT_THAT(variable_symbol_id != SymbolId::invalid());
        KPL_ASSERT_THAT(!llvm_values.contains(variable_symbol_id));
        llvm_values.emplace(variable_symbol_id, alloca);
        symbol_id_scopes.back().push_back(variable_symbol_id);
        codegen_assignment_statement(statement->assignment_statement);
        return {.llvm_value = alloca, .returns = false};
    }

    CodegenResult CodegenPass::codegen_boolean_literal_expression(const BooleanLiteralExpression* expression) {
        KPL_ASSERT_NOT_NULLPTR(expression);
        KPL_ASSERT_THAT(expression->node_kind != ASTNodeKind::Poison);
        return {.llvm_value = llvm::ConstantInt::getBool(context, expression->value), .returns = false};
    }

    CodegenResult CodegenPass::codegen_floating_point_literal_expression(const FloatingPointLiteralExpression* expression) {
        KPL_ASSERT_NOT_NULLPTR(expression);
        KPL_ASSERT_THAT(expression->target_type_id != TypeId::invalid());
        KPL_ASSERT_THAT(expression->node_kind != ASTNodeKind::Poison);
        llvm::Type* llvm_type = get_llvm_type(expression->target_type_id);
        return {.llvm_value = llvm::ConstantFP::get(llvm_type, expression->value), .returns = false};
    }

    CodegenResult CodegenPass::codegen_integer_literal_expression(const IntegerLiteralExpression* expression) {
        KPL_ASSERT_NOT_NULLPTR(expression);
        KPL_ASSERT_THAT(expression->target_type_id != TypeId::invalid());
        KPL_ASSERT_THAT(expression->value_id != StringId::invalid());
        KPL_ASSERT_THAT(expression->node_kind != ASTNodeKind::Poison);
        const std::string& literal_string = StringPool::get().lookup(expression->value_id);
        KPL_ASSERT_THAT(!literal_string.empty());
        const uint8_t radix = get_integer_format_radix(expression->format_kind);
        const Type* target_type = type_table.lookup(expression->target_type_id);
        const uint32_t type_bitwidth = get_number_bitwidth(target_type);
        // We create APInts first in these because ConstantInt::get() doesn't have an overload for strings
        if (is_integer_type(target_type)) {
            // Both signed and unsigned integers use llvm unsigned representation
            // This is because only the bit pattern counts: negative values are created through negation expressions,
            // which handle the negative values
            const llvm::APInt llvm_value(type_bitwidth, literal_string, radix);
            return {.llvm_value = llvm::ConstantInt::get(get_llvm_type(expression->target_type_id), llvm_value), .returns = false};
        } else if (is_floating_point_type(target_type)) {
            if (expression->format_kind == IntegerFormatKind::Decimal) {
                return {.llvm_value = llvm::ConstantFP::get(get_llvm_type(expression->target_type_id), literal_string), .returns = false};
            } else {
                // If the value is not in decimal format it cannot be parsed directly by llvm
                // That why we create an int first and then convert it to a float
                const llvm::APInt llvm_int_value(type_bitwidth, literal_string, radix);
                llvm::APFloat llvm_float_value(0.0f);
                llvm_float_value.convertFromAPInt(llvm_int_value, false, llvm::APFloat::rmNearestTiesToEven);
                return {.llvm_value = llvm::ConstantFP::get(get_llvm_type(expression->target_type_id), llvm_float_value), .returns = false};
            }
        }
        KPL_ASSERT_UNREACHABLE("Target type of IntegerLiteralExpression must be either a signed integer, an unsigned integer or a floating point type");
    }

    CodegenResult CodegenPass::codegen_string_literal_expression(const StringLiteralExpression* expression) {
        KPL_ASSERT_NOT_NULLPTR(expression);
        KPL_ASSERT_THAT(expression->value_id != StringId::invalid());
        KPL_ASSERT_THAT(expression->node_kind != ASTNodeKind::Poison);

        const std::string& string_value = StringPool::get().lookup(expression->value_id);
        KPL_ASSERT_THAT(!string_value.empty());
        // Constant array that holds the string data (null terminated)
        llvm::Constant* data = llvm::ConstantDataArray::getString(context, string_value);
        // Global pointer that points to the constant array
        // This is owned by the llvm module and doesn't have to be freed manually
        llvm::GlobalVariable* global_variable = new llvm::GlobalVariable(*current_llvm_module, data->getType(), true, llvm::GlobalValue::PrivateLinkage, data);

        // Optimisation: tell llvm that the pointer is never going to be compared
        // (only the value of the string is going to be compared, never the reference to the string)
        global_variable->setUnnamedAddr(llvm::GlobalValue::UnnamedAddr::Global);

        // Create i8* to the first element of the constant array
        llvm::Constant* zero = llvm::ConstantInt::get(get_llvm_type(get_builtin_type_id(TypeKind::I32)), 0);
        llvm::Constant* indices[] = {zero, zero};
        llvm::Constant* value = llvm::ConstantExpr::getInBoundsGetElementPtr(data->getType(), global_variable, indices);

        // If strings should be character arrays, the global_variable could be returned (that copies the data)
        return {.llvm_value = value, .returns = false};
    }

    CodegenResult CodegenPass::codegen_binary_expression(const BinaryExpression* expression) {
        KPL_ASSERT_NOT_NULLPTR(expression);
        KPL_ASSERT_NOT_NULLPTR(expression->lhs);
        KPL_ASSERT_NOT_NULLPTR(expression->rhs);
        KPL_ASSERT_THAT(expression->method_symbol_id != SymbolId::invalid());
        KPL_ASSERT_THAT(expression->node_kind != ASTNodeKind::Poison);
        const Symbol* operator_method_symbol = symbol_table.lookup(expression->method_symbol_id);
        if (!operator_method_symbol->is_builtin) {
            const std::vector<Expression*> argument_expression{expression->lhs, expression->rhs};
            const CodegenResult codegen_result = create_call(expression->method_symbol_id,
                argument_expression,
                StringPool::get().lookup(operator_method_symbol->identifier_id));
            // Since some operators have different underlying operators, we may need to create additional llvm instructions for them to behave properly
            // That is what we do in this switch
            switch (expression->operator_kind) {
                case BinaryOperatorKind::NotEquals:
                    return {.llvm_value = create_lneg(codegen_result.llvm_value), .returns = false};
                default:
                    return codegen_result;
            }
        }

        const CodegenResult lhs_cr = codegen_node(expression->lhs);
        KPL_ASSERT_NOT_NULLPTR(lhs_cr.llvm_value);
        const CodegenResult rhs_cr = codegen_node(expression->rhs);
        KPL_ASSERT_NOT_NULLPTR(rhs_cr.llvm_value);

        // The idea here is that builtin operator methods are only implemented for the "same" type
        // (i. e. the object type and parameter types are the same, e. g. i32.__add(i32 a, i32 b))
        // This means that the object type of the prototype symbol is equal to the type of the arguments,
        // which allows to determine which llvm instruction to create
        const PrototypeSymbol* operator_method_prototype_symbol = static_cast<const PrototypeSymbol*>(operator_method_symbol);
        const Type* object_type = type_table.lookup(operator_method_prototype_symbol->object_type_id);
        switch (expression->operator_kind) {
            case BinaryOperatorKind::Plus:
                return {.llvm_value = create_add(lhs_cr.llvm_value, rhs_cr.llvm_value, object_type), .returns = false};
            case BinaryOperatorKind::Minus:
                return {.llvm_value = create_sub(lhs_cr.llvm_value, rhs_cr.llvm_value, object_type), .returns = false};
            case BinaryOperatorKind::Multiplication:
                return {.llvm_value = create_mul(lhs_cr.llvm_value, rhs_cr.llvm_value, object_type), .returns = false};
            case BinaryOperatorKind::Division:
                return {.llvm_value = create_div(lhs_cr.llvm_value, rhs_cr.llvm_value, object_type), .returns = false};
            case BinaryOperatorKind::Modulo:
                return {.llvm_value = create_mod(lhs_cr.llvm_value, rhs_cr.llvm_value, object_type), .returns = false};
            case BinaryOperatorKind::LessThan:
                return {.llvm_value = create_less_than(lhs_cr.llvm_value, rhs_cr.llvm_value, object_type), .returns = false};
            case BinaryOperatorKind::GreaterThan:
                return {.llvm_value = create_greater_than(lhs_cr.llvm_value, rhs_cr.llvm_value, object_type), .returns = false};
            case BinaryOperatorKind::Equals:
                return {.llvm_value = create_equals(lhs_cr.llvm_value, rhs_cr.llvm_value, object_type), .returns = false};
            case BinaryOperatorKind::NotEquals:
                return {.llvm_value = create_not_equals(lhs_cr.llvm_value, rhs_cr.llvm_value, object_type), .returns = false};
            case BinaryOperatorKind::LessEquals:
                return {.llvm_value = create_less_equals(lhs_cr.llvm_value, rhs_cr.llvm_value, object_type), .returns = false};
            case BinaryOperatorKind::GreaterEquals:
                return {.llvm_value = create_greater_equals(lhs_cr.llvm_value, rhs_cr.llvm_value, object_type), .returns = false};
            case BinaryOperatorKind::LogicalAnd:
                KPL_ASSERT_THAT(object_type->id == get_builtin_type_id(TypeKind::Bool));
                return {.llvm_value = create_logical_and(lhs_cr.llvm_value, rhs_cr.llvm_value), .returns = false};
            case BinaryOperatorKind::LogicalOr:
                KPL_ASSERT_THAT(object_type->id == get_builtin_type_id(TypeKind::Bool));
                return {.llvm_value = create_logical_or(lhs_cr.llvm_value, rhs_cr.llvm_value), .returns = false};
        }
        KPL_ASSERT_UNREACHABLE("Missing codegen implementation for binary operator kind '{}'", expression->operator_kind);
    }

    CodegenResult CodegenPass::codegen_call_expression(const CallExpression* expression) {
        KPL_ASSERT_NOT_NULLPTR(expression);
        KPL_ASSERT_THAT(expression->symbol_id != SymbolId::invalid());
        KPL_ASSERT_THAT(!expression->identifier_path.identifier_parts.empty());
        KPL_ASSERT_THAT(expression->node_kind != ASTNodeKind::Poison);

        // Create the builtin cast if it's one
        if (expression->cast_data.is_builtin_cast) {
            const Type* original_type = type_table.lookup(expression->cast_data.original_argument_type_id);
            const Symbol* callee_symbol = symbol_table.lookup(expression->symbol_id);
            KPL_ASSERT_THAT(callee_symbol->get_symbol_kind() == SymbolKind::Prototype);
            KPL_ASSERT_THAT(callee_symbol->type_id != TypeId::invalid());
            const Type* target_type = type_table.lookup(callee_symbol->type_id);
            const CodegenResult codegen_result = codegen_node(expression->arguments[0]);
            KPL_ASSERT_NOT_NULLPTR(codegen_result.llvm_value);
            return {
                .llvm_value = create_cast(codegen_result.llvm_value, original_type, target_type),
                .returns = false,
            };
        }

        // Create the normal call otherwise
        return create_call(expression->symbol_id, expression->arguments, get_full_identifier_from_path(expression->identifier_path));
    }

    // clang-format off
    CodegenResult CodegenPass::create_call(SymbolId prototype_symbol_id,
        const std::vector<Expression*>& arguments,
        const std::string& prototype_identifier)
    {
        // clang-format on
        KPL_ASSERT_THAT(prototype_symbol_id != SymbolId::invalid());
        KPL_ASSERT_THAT(llvm_values.contains(prototype_symbol_id));
        llvm::Function* llvm_function = static_cast<llvm::Function*>(llvm_values[prototype_symbol_id]);
        // llvm can't create a call to a function in a different module
        // That's why we use getOrInsertFunction to create an extern declaration if it doesn't exist
        llvm::FunctionCallee llvm_function_callee = current_llvm_module->getOrInsertFunction(llvm_function->getName(), llvm_function->getFunctionType());
        const Symbol* symbol = symbol_table.lookup(prototype_symbol_id);
        KPL_ASSERT_THAT(symbol->get_symbol_kind() == SymbolKind::Prototype);
        const PrototypeSymbol* prototype_symbol = static_cast<const PrototypeSymbol*>(symbol);
        const bool is_variadic = prototype_symbol->is_variadic;
        const size_t parameter_count = prototype_symbol->parameter_type_ids.size();
        KPL_ASSERT_THAT(is_variadic == llvm_function->isVarArg(), "Internal variadic: {}, LLVM variadic: {}", is_variadic, llvm_function->isVarArg());
        if (!is_variadic) {
            KPL_ASSERT_THAT(arguments.size() == parameter_count,
                "Internal arg count: {}, internal parameter count: {}",
                arguments.size(),
                parameter_count);
            KPL_ASSERT_THAT(arguments.size() == llvm_function->arg_size(),
                "Internal arg count: {}, LLVM arg count: {}",
                arguments.size(),
                llvm_function->arg_size());
        }

        std::vector<llvm::Value*> arg_values;
        for (size_t i = 0; i < arguments.size(); i++) {
            KPL_ASSERT_NOT_NULLPTR(arguments[i]);
            const CodegenResult codegen_result = codegen_node(arguments[i]);
            KPL_ASSERT_NOT_NULLPTR(codegen_result.llvm_value);
            // Promote all variadic float arguments to doubles (this is required for C functions)
            if (is_variadic && i >= parameter_count && codegen_result.llvm_value->getType() == llvm::Type::getFloatTy(context)) {
                llvm::Value* promoted_llvm_value = builder.CreateFPExt(codegen_result.llvm_value, llvm::Type::getDoubleTy(context));
                arg_values.push_back(promoted_llvm_value);
            } else {
                arg_values.push_back(codegen_result.llvm_value);
            }
        }

        llvm::Value* value = nullptr;
        KPL_ASSERT_THAT(symbol->type_id != TypeId::invalid());
#ifndef NDEBUG
        // llvm void instructions cannot have identifiers, so only provide it if it's non void
        if (symbol->type_id == get_builtin_type_id(TypeKind::Void)) {
            value = builder.CreateCall(llvm_function_callee, std::move(arg_values));
        } else {
            value = builder.CreateCall(llvm_function_callee, std::move(arg_values), prototype_identifier);
        }
#else
        value = builder.CreateCall(llvm_function_callee, std::move(arg_values));
#endif
        return {.llvm_value = value, .returns = false};
    }

    CodegenResult CodegenPass::codegen_member_expression(const MemberExpression* expression) {
        KPL_ASSERT_NOT_NULLPTR(expression);
        KPL_ASSERT_THAT(expression->object_symbol_id != SymbolId::invalid());
        KPL_ASSERT_THAT(!std::holds_alternative<std::monostate>(expression->access_data));
        KPL_ASSERT_THAT(expression->node_kind != ASTNodeKind::Poison);
        llvm::Value* value = std::visit([this, expression](const auto& member_access_data) -> llvm::Value* {
            using ValueType = std::decay_t<decltype(member_access_data)>;
            if constexpr (std::is_same_v<ValueType, std::vector<StructMemberAccessData>>) {
                KPL_ASSERT_THAT(llvm_values.contains(expression->object_symbol_id));
                KPL_ASSERT_THAT(llvm::isa<llvm::AllocaInst>(llvm_values[expression->object_symbol_id]));
                llvm::Value* gep = llvm_values[expression->object_symbol_id];
                for (const StructMemberAccessData& access_data : member_access_data) {
                    KPL_ASSERT_THAT(access_data.struct_type_id != TypeId::invalid());
                    llvm::Type* llvm_type = get_llvm_type(access_data.struct_type_id);
                    KPL_ASSERT_THAT(llvm::isa<llvm::StructType>(llvm_type));
                    llvm::StructType* llvm_struct_type = llvm::cast<llvm::StructType>(llvm_type);
                    gep = builder.CreateStructGEP(llvm_struct_type, gep, access_data.member_index);
                }
                KPL_ASSERT_THAT(expression->member_type_id != TypeId::invalid());
                return builder.CreateLoad(get_llvm_type(expression->member_type_id), gep);
            } else if constexpr (std::is_same_v<ValueType, EnumMemberAccessData>) {
                Type* member_type = type_table.lookup(expression->member_type_id);
                KPL_ASSERT_THAT(member_type->type_kind == TypeKind::Enum);
                EnumType* enum_type = static_cast<EnumType*>(member_type);
                KPL_ASSERT_THAT(enum_type->members.contains(member_access_data.member_identifier_id));
                const StringId value_identifier_id = enum_type->members[member_access_data.member_identifier_id].value_id;
                const std::string& value_string = StringPool::get().lookup(value_identifier_id);
                KPL_ASSERT_THAT(member_access_data.underlying_type_id != TypeId::invalid());
                const uint8_t radix = get_integer_format_radix(IntegerFormatKind::Decimal);
                const Type* underlying_enum_type = type_table.lookup(member_access_data.underlying_type_id);
                const uint32_t type_bitwidth = get_number_bitwidth(underlying_enum_type);
                const llvm::APInt llvm_value(type_bitwidth, value_string, radix);
                return llvm::ConstantInt::get(get_llvm_type(expression->member_type_id), llvm_value);
            }
            KPL_ASSERT_UNREACHABLE("Missing visit implementation for MemberAccessData '{}'", typeid(member_access_data).name());
        },
            expression->access_data);
        return {.llvm_value = value, .returns = false};
    }

    CodegenResult CodegenPass::codegen_object_initializer_expression(const ObjectInitializerExpression* expression) {
        KPL_ASSERT_NOT_NULLPTR(expression);
        KPL_ASSERT_THAT(expression->type_id != TypeId::invalid());
        KPL_ASSERT_THAT(expression->node_kind != ASTNodeKind::Poison);
        const Type* type = type_table.lookup(expression->type_id);
        KPL_ASSERT_THAT(type->type_kind == TypeKind::Struct);
        const StructType* struct_type = static_cast<const StructType*>(type);

        llvm::Type* llvm_type = get_llvm_type(expression->type_id);
        KPL_ASSERT_THAT(llvm::isa<llvm::StructType>(llvm_type));
        llvm::StructType* llvm_struct_type = llvm::cast<llvm::StructType>(llvm_type);

        llvm::Value* llvm_value = llvm::Constant::getNullValue(llvm_struct_type);
        for (const MemberInitializerData& member_initializer_data : expression->member_initializers) {
            KPL_ASSERT_NOT_NULLPTR(member_initializer_data.value_expression);
            KPL_ASSERT_THAT(member_initializer_data.identifier_id != StringId::invalid());
            KPL_ASSERT_THAT(member_initializer_data.value_expression->node_kind != ASTNodeKind::Poison);
            const CodegenResult codegen_result = codegen_node(member_initializer_data.value_expression);
            KPL_ASSERT_NOT_NULLPTR(codegen_result.llvm_value);
            const uint32_t field_index = struct_type->get_member_index(member_initializer_data.identifier_id);
            llvm_value = builder.CreateInsertValue(llvm_value, codegen_result.llvm_value, {field_index});
        }
        return {.llvm_value = llvm_value, .returns = false};
    }

    CodegenResult CodegenPass::codegen_unary_expression(const UnaryExpression* expression) {
        KPL_ASSERT_NOT_NULLPTR(expression);
        KPL_ASSERT_NOT_NULLPTR(expression->expression);
        KPL_ASSERT_THAT(expression->target_type_id != TypeId::invalid());
        KPL_ASSERT_THAT(expression->node_kind != ASTNodeKind::Poison);
        if (expression->method_symbol_id != SymbolId::invalid()) {
            const Symbol* operator_method_symbol = symbol_table.lookup(expression->method_symbol_id);
            if (!operator_method_symbol->is_builtin) {
                const std::vector<Expression*> arguments{expression->expression};
                return create_call(expression->method_symbol_id, arguments, StringPool::get().lookup(operator_method_symbol->identifier_id));
            }
        }

        const CodegenResult codegen_result = codegen_node(expression->expression);
        KPL_ASSERT_NOT_NULLPTR(codegen_result.llvm_value);
        const Type* target_type = type_table.lookup(expression->target_type_id);
        switch (expression->operator_kind) {
            case UnaryOperatorKind::LogicalNegation:
                return {.llvm_value = create_lneg(codegen_result.llvm_value), .returns = false};
            case UnaryOperatorKind::MathematicalNegation:
                return {.llvm_value = create_mneg(codegen_result.llvm_value, target_type), .returns = false};
        }
        KPL_ASSERT_UNREACHABLE("Missing codegen implementation for unary operator kind '{}'", static_cast<int>(expression->operator_kind));
    }

    CodegenResult CodegenPass::codegen_variable_expression(const VariableExpression* expression) {
        KPL_ASSERT_NOT_NULLPTR(expression);
        KPL_ASSERT_THAT(expression->node_kind != ASTNodeKind::Poison);
        KPL_ASSERT_THAT(expression->symbol_id != SymbolId::invalid());
        KPL_ASSERT_THAT(expression->identifier_id != StringId::invalid());
        KPL_ASSERT_THAT(llvm_values.contains(expression->symbol_id));
        KPL_ASSERT_THAT(llvm::isa<llvm::AllocaInst>(llvm_values[expression->symbol_id]));

        const Symbol* symbol = symbol_table.lookup(expression->symbol_id);
        KPL_ASSERT_THAT(symbol->type_id != TypeId::invalid());
        KPL_ASSERT_THAT(symbol->get_symbol_kind() == SymbolKind::Variable);
#ifndef NDEBUG
        const std::string& identifier = StringPool::get().lookup(expression->identifier_id);
        KPL_ASSERT_THAT(!identifier.empty());
        llvm::Value* value = builder.CreateLoad(get_llvm_type(symbol->type_id), llvm_values[expression->symbol_id], identifier);
#else
        llvm::Value* value = builder.CreateLoad(get_llvm_type(symbol->type_id), llvm_values[expression->symbol_id]);
#endif
        return {.llvm_value = value, .returns = false};
    }

    llvm::Value* CodegenPass::create_add(llvm::Value* lhs, llvm::Value* rhs, const Type* type) {
        KPL_ASSERT_NOT_NULLPTR(lhs);
        KPL_ASSERT_NOT_NULLPTR(rhs);
        KPL_ASSERT_NOT_NULLPTR(type);
        if (is_integer_type(type)) {
            return builder.CreateAdd(lhs, rhs);
        } else if (is_floating_point_type(type)) {
            return builder.CreateFAdd(lhs, rhs);
        }
        KPL_ASSERT_UNREACHABLE("Missing create add implementation for type '{}'", *type);
    }

    llvm::Value* CodegenPass::create_sub(llvm::Value* lhs, llvm::Value* rhs, const Type* type) {
        KPL_ASSERT_NOT_NULLPTR(lhs);
        KPL_ASSERT_NOT_NULLPTR(rhs);
        KPL_ASSERT_NOT_NULLPTR(type);
        if (is_integer_type(type)) {
            return builder.CreateSub(lhs, rhs);
        } else if (is_floating_point_type(type)) {
            return builder.CreateFSub(lhs, rhs);
        }
        KPL_ASSERT_UNREACHABLE("Missing create sub implementation for type '{}'", *type);
    }

    llvm::Value* CodegenPass::create_mul(llvm::Value* lhs, llvm::Value* rhs, const Type* type) {
        KPL_ASSERT_NOT_NULLPTR(lhs);
        KPL_ASSERT_NOT_NULLPTR(rhs);
        KPL_ASSERT_NOT_NULLPTR(type);
        if (is_integer_type(type)) {
            return builder.CreateMul(lhs, rhs);
        } else if (is_floating_point_type(type)) {
            return builder.CreateFMul(lhs, rhs);
        }
        KPL_ASSERT_UNREACHABLE("Missing create mul implementation for type '{}'", *type);
    }

    llvm::Value* CodegenPass::create_div(llvm::Value* lhs, llvm::Value* rhs, const Type* type) {
        KPL_ASSERT_NOT_NULLPTR(lhs);
        KPL_ASSERT_NOT_NULLPTR(rhs);
        KPL_ASSERT_NOT_NULLPTR(type);
        if (is_signed_integer_type(type)) {
            return builder.CreateSDiv(lhs, rhs);
        } else if (is_unsigned_integer_type(type)) {
            return builder.CreateUDiv(lhs, rhs);
        } else if (is_floating_point_type(type)) {
            return builder.CreateFDiv(lhs, rhs);
        }
        KPL_ASSERT_UNREACHABLE("Missing create div implementation for type '{}'", *type);
    }

    llvm::Value* CodegenPass::create_mod(llvm::Value* lhs, llvm::Value* rhs, const Type* type) {
        KPL_ASSERT_NOT_NULLPTR(lhs);
        KPL_ASSERT_NOT_NULLPTR(rhs);
        KPL_ASSERT_NOT_NULLPTR(type);
        if (is_signed_integer_type(type)) {
            return builder.CreateSRem(lhs, rhs);
        } else if (is_unsigned_integer_type(type)) {
            return builder.CreateURem(lhs, rhs);
        } else if (is_floating_point_type(type)) {
            return builder.CreateFRem(lhs, rhs);
        }
        KPL_ASSERT_UNREACHABLE("Missing create mod implementation for type '{}'", *type);
    }

    llvm::Value* CodegenPass::create_less_than(llvm::Value* lhs, llvm::Value* rhs, const Type* type) {
        KPL_ASSERT_NOT_NULLPTR(lhs);
        KPL_ASSERT_NOT_NULLPTR(rhs);
        KPL_ASSERT_NOT_NULLPTR(type);
        if (is_signed_integer_type(type)) {
            return builder.CreateICmpSLT(lhs, rhs);
        } else if (is_unsigned_integer_type(type)) {
            return builder.CreateICmpULT(lhs, rhs);
        } else if (is_floating_point_type(type)) {
            return builder.CreateFCmpULT(lhs, rhs);
        }
        KPL_ASSERT_UNREACHABLE("Missing create less than implementation for type '{}'", *type);
    }

    llvm::Value* CodegenPass::create_greater_than(llvm::Value* lhs, llvm::Value* rhs, const Type* type) {
        KPL_ASSERT_NOT_NULLPTR(lhs);
        KPL_ASSERT_NOT_NULLPTR(rhs);
        KPL_ASSERT_NOT_NULLPTR(type);
        if (is_signed_integer_type(type)) {
            return builder.CreateICmpSGT(lhs, rhs);
        } else if (is_unsigned_integer_type(type)) {
            return builder.CreateICmpUGT(lhs, rhs);
        } else if (is_floating_point_type(type)) {
            return builder.CreateFCmpUGT(lhs, rhs);
        }
        KPL_ASSERT_UNREACHABLE("Missing create greater than implementation for type '{}'", *type);
    }

    llvm::Value* CodegenPass::create_equals(llvm::Value* lhs, llvm::Value* rhs, const Type* type) {
        KPL_ASSERT_NOT_NULLPTR(lhs);
        KPL_ASSERT_NOT_NULLPTR(rhs);
        KPL_ASSERT_NOT_NULLPTR(type);
        if (is_integer_type(type)) {
            return builder.CreateICmpEQ(lhs, rhs);
        } else if (is_floating_point_type(type)) {
            return builder.CreateFCmpUEQ(lhs, rhs);
        } else if (type->id == get_builtin_type_id(TypeKind::Bool)) {
            return builder.CreateICmpEQ(lhs, rhs);
        }
        KPL_ASSERT_UNREACHABLE("Missing create equals implementation for type '{}'", *type);
    }

    llvm::Value* CodegenPass::create_not_equals(llvm::Value* lhs, llvm::Value* rhs, const Type* type) {
        KPL_ASSERT_NOT_NULLPTR(lhs);
        KPL_ASSERT_NOT_NULLPTR(rhs);
        KPL_ASSERT_NOT_NULLPTR(type);
        if (is_integer_type(type)) {
            return builder.CreateICmpNE(lhs, rhs);
        } else if (is_floating_point_type(type)) {
            return builder.CreateFCmpUNE(lhs, rhs);
        } else if (type->id == get_builtin_type_id(TypeKind::Bool)) {
            return builder.CreateICmpNE(lhs, rhs);
        }
        KPL_ASSERT_UNREACHABLE("Missing create not equals implementation for type '{}'", *type);
    }

    llvm::Value* CodegenPass::create_less_equals(llvm::Value* lhs, llvm::Value* rhs, const Type* type) {
        KPL_ASSERT_NOT_NULLPTR(lhs);
        KPL_ASSERT_NOT_NULLPTR(rhs);
        KPL_ASSERT_NOT_NULLPTR(type);
        if (is_signed_integer_type(type)) {
            return builder.CreateICmpSLE(lhs, rhs);
        } else if (is_unsigned_integer_type(type)) {
            return builder.CreateICmpULE(lhs, rhs);
        } else if (is_floating_point_type(type)) {
            return builder.CreateFCmpULE(lhs, rhs);
        }
        KPL_ASSERT_UNREACHABLE("Missing create less equals implementation for type '{}'", *type);
    }

    llvm::Value* CodegenPass::create_greater_equals(llvm::Value* lhs, llvm::Value* rhs, const Type* type) {
        KPL_ASSERT_NOT_NULLPTR(lhs);
        KPL_ASSERT_NOT_NULLPTR(rhs);
        KPL_ASSERT_NOT_NULLPTR(type);
        if (is_signed_integer_type(type)) {
            return builder.CreateICmpSGE(lhs, rhs);
        } else if (is_unsigned_integer_type(type)) {
            return builder.CreateICmpUGE(lhs, rhs);
        } else if (is_floating_point_type(type)) {
            return builder.CreateFCmpUGE(lhs, rhs);
        }
        KPL_ASSERT_UNREACHABLE("Missing create greater equals implementation for type '{}'", *type);
    }

    llvm::Value* CodegenPass::create_logical_and(llvm::Value* lhs, llvm::Value* rhs) {
        KPL_ASSERT_NOT_NULLPTR(lhs);
        KPL_ASSERT_NOT_NULLPTR(rhs);
        return builder.CreateLogicalAnd(lhs, rhs);
    }

    llvm::Value* CodegenPass::create_logical_or(llvm::Value* lhs, llvm::Value* rhs) {
        KPL_ASSERT_NOT_NULLPTR(lhs);
        KPL_ASSERT_NOT_NULLPTR(rhs);
        return builder.CreateLogicalOr(lhs, rhs);
    }

    llvm::Value* CodegenPass::create_cast(llvm::Value* value, const Type* original_type, const Type* target_type) {
        KPL_ASSERT_NOT_NULLPTR(value);
        KPL_ASSERT_NOT_NULLPTR(original_type);
        KPL_ASSERT_NOT_NULLPTR(target_type);
        KPL_ASSERT_THAT(original_type != target_type);
        // Translate enums to their underlying types
        if (original_type->type_kind == TypeKind::Enum) {
            const EnumType* original_enum_type = static_cast<const EnumType*>(original_type);
            KPL_ASSERT_THAT(original_enum_type->underlying_type_id != TypeId::invalid());
            original_type = type_table.lookup(original_enum_type->underlying_type_id);
        }
        if (target_type->type_kind == TypeKind::Enum) {
            const EnumType* target_enum_type = static_cast<const EnumType*>(target_type);
            KPL_ASSERT_THAT(target_enum_type->underlying_type_id != TypeId::invalid());
            target_type = type_table.lookup(target_enum_type->underlying_type_id);
        }

        switch (target_type->type_kind) {
            case TypeKind::Void:
            case TypeKind::String:
            case TypeKind::Struct:
            case TypeKind::Enum:
                KPL_ASSERT_UNREACHABLE("Can't create a builtin cast to target type '{}'", *target_type);

            case TypeKind::Bool:
                return create_cast_to_bool(value, original_type);
            case TypeKind::I8:
                return create_cast_to_int<int8_t>(value, original_type, target_type, true);
            case TypeKind::I16:
                return create_cast_to_int<int16_t>(value, original_type, target_type, true);
            case TypeKind::I32:
                return create_cast_to_int<int32_t>(value, original_type, target_type, true);
            case TypeKind::I64:
                return create_cast_to_int<int64_t>(value, original_type, target_type, true);
            case TypeKind::U8:
                return create_cast_to_int<uint8_t>(value, original_type, target_type, false);
            case TypeKind::U16:
                return create_cast_to_int<uint16_t>(value, original_type, target_type, false);
            case TypeKind::U32:
                return create_cast_to_int<uint32_t>(value, original_type, target_type, false);
            case TypeKind::U64:
                return create_cast_to_int<uint64_t>(value, original_type, target_type, false);
            case TypeKind::F32:
                return create_cast_to_f32(value, original_type);
            case TypeKind::F64:
                return create_cast_to_f64(value, original_type);
        }
        KPL_ASSERT_UNREACHABLE("Missing create cast implementation for target type '{}'", *target_type);
    }

    llvm::Value* CodegenPass::create_cast_to_bool(llvm::Value* value, const Type* original_type) {
        KPL_ASSERT_NOT_NULLPTR(value);
        KPL_ASSERT_NOT_NULLPTR(original_type);
        KPL_ASSERT_THAT(is_builtin_type(original_type));
        KPL_ASSERT_THAT(original_type->id != get_builtin_type_id(TypeKind::Bool), "Can't create redundant cast for type '{}'", *original_type);
        llvm::Type* llvm_original_type = get_builtin_llvm_type(original_type->type_kind, context);
        if (is_integer_type(original_type)) {
            return builder.CreateICmpNE(value, llvm::ConstantInt::get(llvm_original_type, 0));
        } else if (is_floating_point_type(original_type)) {
            return builder.CreateFCmpONE(value, llvm::ConstantFP::get(llvm_original_type, 0));
        }
        KPL_ASSERT_UNREACHABLE("Missing create cast to bool implementation for original type '{}'", *original_type);
    }

    llvm::Value* CodegenPass::create_cast_to_f32(llvm::Value* value, const Type* original_type) {
        KPL_ASSERT_NOT_NULLPTR(value);
        KPL_ASSERT_NOT_NULLPTR(original_type);
        KPL_ASSERT_THAT(original_type->id != get_builtin_type_id(TypeKind::F32));
        if (is_signed_integer_type(original_type)) {
            return builder.CreateSIToFP(value, llvm::Type::getFloatTy(context));
        } else if (is_unsigned_integer_type(original_type)) {
            return builder.CreateUIToFP(value, llvm::Type::getFloatTy(context));
        } else if (original_type->id == get_builtin_type_id(TypeKind::F64)) {
            return builder.CreateFPTrunc(value, llvm::Type::getFloatTy(context));
        }
        KPL_ASSERT_UNREACHABLE("Missing create cast to f32 implementation for original type '{}'", *original_type);
    }

    llvm::Value* CodegenPass::create_cast_to_f64(llvm::Value* value, const Type* original_type) {
        KPL_ASSERT_NOT_NULLPTR(value);
        KPL_ASSERT_NOT_NULLPTR(original_type);
        KPL_ASSERT_THAT(original_type->id != get_builtin_type_id(TypeKind::F64));
        if (is_integer_type(original_type)) {
            return builder.CreateSIToFP(value, llvm::Type::getDoubleTy(context));
        } else if (is_unsigned_integer_type(original_type)) {
            return builder.CreateUIToFP(value, llvm::Type::getDoubleTy(context));
        } else if (original_type->id == get_builtin_type_id(TypeKind::F32)) {
            return builder.CreateFPExt(value, llvm::Type::getDoubleTy(context));
        }
        KPL_ASSERT_UNREACHABLE("Missing create cast to f64 implementation for original type '{}'", *original_type);
    }

    llvm::Value* CodegenPass::create_lneg(llvm::Value* value) {
        KPL_ASSERT_NOT_NULLPTR(value);
        return builder.CreateNot(value);
    }

    llvm::Value* CodegenPass::create_mneg(llvm::Value* value, const Type* type) {
        KPL_ASSERT_NOT_NULLPTR(value);
        KPL_ASSERT_NOT_NULLPTR(type);
        if (is_integer_type(type)) {
            return builder.CreateNeg(value);
        } else if (is_floating_point_type(type)) {
            return builder.CreateFNeg(value);
        }
        KPL_ASSERT_UNREACHABLE("Missing create mathematical negation implementation for type '{}'", *type);
    }

}
