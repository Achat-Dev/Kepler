// SPDX-License-Identifier: AGPL-3.0-or-later
/*
 * Copyright (c) 2026 Lion Schulz
 *
 * This file is part of the compiler for the Kepler programming language, which is licensed under the GNU Affero General Public License version 3 or later.
 * You should have received a copy of the license along with this program.
 * If not, see <https://www.gnu.org/licenses/>
 */

#include "semantic_analysis/symbol_table.hpp"
#include "ast/ast_node.hpp"
#include "ast/prototype.hpp"
#include "diagnostics/diagnostic.hpp"
#include "lexer/operator_kind.hpp"
#include "semantic_analysis/module.hpp"
#include "semantic_analysis/scope.hpp"
#include "semantic_analysis/symbol.hpp"
#include "semantic_analysis/symbol_id.hpp"
#include "type_system/type.hpp"
#include "utils/arena_allocator.hpp"
#include "utils/assert.hpp"
#include "utils/constants.hpp"
#include "utils/identifier_path.hpp"
#include "utils/log.hpp"
#include "utils/string_pool.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <iterator>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace kepler {

    namespace {
        const std::unordered_set<SymbolKind> all_symbol_kinds = {SymbolKind::Variable, SymbolKind::Prototype, SymbolKind::Type};
    }

    SymbolTable::SymbolTable(TypeTable& type_table)
        : type_table(type_table), symbol_allocator(kibibyte_size * 32, "symbols") {
        // Create the root module, which acts as the container for all other modules
        // This makes it easier to search for modules
        // The identifier of the root module is empty so that it can never be extended or imported by the user
        modules.push_back({.id = {.value = 0}, .full_identifier_id = StringPool::get().store("")});

        // Create the global module, which is implicitely imported by all modules and contains all builtin types and functions
        const ModuleId global_module_id{.value = 1};
        modules.push_back({.id = global_module_id, .full_identifier_id = StringPool::get().store("__global")});
        open_scope(global_module_id, ScopeKind::File);
    }

    std::vector<Symbol*> SymbolTable::ScopeEntryVisitHandler::operator()(SymbolId symbol_id) const {
        KPL_ASSERT_NOT_NULLPTR(symbol_table);
        KPL_ASSERT_THAT(symbol_id.value < symbol_table->symbols.size(),
            "Symbol count: {}, received id: {}",
            symbol_table->symbols.size(),
            symbol_id.value);
        Symbol* symbol = symbol_table->symbols[symbol_id.value];
        if (is_imported_module) {
            // TODO (improvement): Maybe create a special diagnostic if a fitting symbol is found but it is not exported
            // (That diagnostic shouldn't be displayed immediately, but only when no fitting symbol is found in all imported modules)
            if (is_export_linkage_kind(symbol->linkage_kind)) {
                return std::vector<Symbol*>{symbol};
            } else {
                return std::vector<Symbol*>{};
            }
        }
        return std::vector<Symbol*>{symbol};
    }

    std::vector<Symbol*> SymbolTable::ScopeEntryVisitHandler::operator()(const std::vector<SymbolId>& symbol_ids) const {
        KPL_ASSERT_NOT_NULLPTR(symbol_table);
        std::vector<Symbol*> result;
        for (const SymbolId symbol_id : symbol_ids) {
            KPL_ASSERT_THAT(symbol_id.value < symbol_table->symbols.size(),
                "Symbol count: {}, received id: {}",
                symbol_table->symbols.size(),
                symbol_id.value);
            Symbol* symbol = symbol_table->symbols[symbol_id.value];
            const SymbolKind symbol_kind = symbol->get_symbol_kind();
            KPL_ASSERT_THAT(is_overloadable_symbol(symbol_kind));
            if (is_imported_module) {
                // TODO (improvement): Maybe create a special diagnostic if a fitting symbol is found but it is not exported
                // (That diagnostic shouldn't be displayed immediately, but only when no fitting symbol is found in all imported modules)
                if (is_export_linkage_kind(symbol->linkage_kind)) {
                    result.push_back(symbol);
                }
            } else {
                result.push_back(symbol);
            }
        }
        return result;
    }

    ModuleId SymbolTable::create_module(const IdentifierPath& module_path) {
        KPL_ASSERT_THAT(!module_path.identifier_parts.empty());
        Module* module = get_root_module();
        // Walk the module path and create all missing modules along the way
        for (size_t i = 0; i < module_path.identifier_parts.size(); i++) {
            const StringId part_identifier_id = module_path.identifier_parts[i].identifier_id;
            KPL_ASSERT_THAT(part_identifier_id != StringId::invalid());
            const auto it = module->submodule_ids.find(part_identifier_id);
            if (it == module->submodule_ids.end()) {
                const ModuleId submodule_id = {.value = static_cast<uint32_t>(modules.size())};
                const auto [it, emplaced] = module->submodule_ids.emplace(part_identifier_id, submodule_id);
                KPL_ASSERT_THAT(emplaced);
                // Important: Do this last because otherwise the module pointer might be invalidated by the push
                const auto it_begin = module_path.identifier_parts.begin();
                // +1 because i is the index and the vector creation needs the size
                const IdentifierPath submodule_path{
                    .identifier_parts = std::vector<IdentifierPathPart>(it_begin, it_begin + i + 1),
                    .separator_id = module_path.separator_id,
                };
                modules.push_back({
                    .id = submodule_id,
                    .full_identifier_id = StringPool::get().store(get_full_identifier_from_path(submodule_path)),
                });
                open_scope(submodule_id, ScopeKind::File);
                module = &modules[submodule_id.value];
            } else {
                module = &modules[it->second.value];
            }
        }
        KPL_ASSERT_THAT(module != get_root_module());
        module->imported_module_ids.push_back(get_global_module()->id);
        return module->id;
    }

    std::expected<ModuleId, Diagnostic> SymbolTable::register_imported_module(ModuleId module_id, const IdentifierPath& imported_module_path) {
        KPL_ASSERT_THAT(module_id.value < modules.size(), "Module count: {}, received id: {}", modules.size(), module_id.value);
        KPL_ASSERT_THAT(!imported_module_path.identifier_parts.empty());
        Module* imported_module = find_submodule(get_root_module(), imported_module_path);
        if (imported_module == nullptr) {
            return std::unexpected(Diagnostic{
                .code = DiagnosticCode::UnknownModule,
                .message = std::format("Unknown imported module '{}'", get_full_identifier_from_path(imported_module_path)),
            });
        }

        Module& module = modules[module_id.value];
        if (&module == imported_module) {
            return std::unexpected(Diagnostic{
                .code = DiagnosticCode::ImportOfSelf,
                .message = std::format("Can't import self. The import is discarded, but consider removing it."),
            });
        }

        const auto it_begin = module.imported_module_ids.begin();
        const auto it_end = module.imported_module_ids.end();
        if (std::find(it_begin, it_end, imported_module->id) != it_end) {
            return std::unexpected(Diagnostic{
                .code = DiagnosticCode::RedundantImport,
                .message = std::format("Module '{}' is already imported. Redundant imports are discarded, but consider removing them.",
                    StringPool::get().lookup(imported_module->full_identifier_id)),
            });
        }
        module.imported_module_ids.push_back(imported_module->id);
        return imported_module->id;
    }

    std::expected<SymbolId, Diagnostic> SymbolTable::create_type(ModuleId module_id, StringId identifier_id, LinkageKind linkage_kind, bool is_builtin) {
        KPL_ASSERT_THAT(module_id.value < modules.size(), "Module count: {}, received id: {}", modules.size(), module_id.value);
        KPL_ASSERT_THAT(identifier_id != StringId::invalid());
        Module& module = modules[module_id.value];
        KPL_ASSERT_THAT(module.current_scope_id.value < scopes.size(), "Scope count: {}, received id: {}", scopes.size(), module.current_scope_id.value);
        KPL_ASSERT_THAT(module.current_scope_id == module.scope_ids.front()); // Types can only be defined on the top level
        // Types are created first, so this can only return other Types
        const auto found_symbols = find_symbols_of_kinds(module_id, identifier_id, all_symbol_kinds, false, false, true);
        KPL_ASSERT_THAT(found_symbols.has_value());
        const std::vector<Symbol*> existing_symbols = found_symbols.value();
        if (!existing_symbols.empty()) {
            return std::unexpected(Diagnostic{
                .code = DiagnosticCode::SymbolAlreadyExists,
                .message = std::format("Type with name '{}' already exists in module '{}'",
                    StringPool::get().lookup(identifier_id),
                    StringPool::get().lookup(module.full_identifier_id)),
            });
        }

        Scope& scope = scopes[module.current_scope_id.value];
        const SymbolId symbol_id{.value = static_cast<uint32_t>(symbols.size())};
        scope.contained_symbols.emplace(identifier_id, symbol_id);
        Symbol* symbol = symbol_allocator.allocate<TypeSymbol>(symbol_id, module_id, scope.id, identifier_id, linkage_kind, is_builtin);
        symbols.push_back(symbol);
        return symbol_id;
    }

    std::expected<SymbolId, Diagnostic> SymbolTable::create_variable(ModuleId module_id, TypeId type_id, StringId identifier_id) {
        KPL_ASSERT_THAT(module_id.value < modules.size(), "Module count: {}, received id: {}", modules.size(), module_id.value);
        KPL_ASSERT_THAT(type_id != TypeId::invalid());
        KPL_ASSERT_THAT(identifier_id != StringId::invalid());
        Module& module = modules[module_id.value];
        KPL_ASSERT_THAT(module.current_scope_id.value < scopes.size(), "Scope count: {}, received id: {}", scopes.size(), module.current_scope_id.value);
        const auto found_symbol = find_symbols_of_kinds(module_id, identifier_id, all_symbol_kinds, false, false, true);
        KPL_ASSERT_THAT(found_symbol.has_value());
        const std::vector<Symbol*> existing_symbols = found_symbol.value();
        if (!existing_symbols.empty()) {
            const std::string& identifier = StringPool::get().lookup(identifier_id);
            if (existing_symbols.size() == 1) {
                if (existing_symbols[0]->scope_id == module.current_scope_id) {
                    return std::unexpected(Diagnostic{
                        .code = DiagnosticCode::SymbolAlreadyExists,
                        .message = std::format("Symbol with name '{}' already exists in the current scope", identifier),
                    });
                }
            }
            return std::unexpected(Diagnostic{
                .code = DiagnosticCode::SymbolAlreadyExists,
                .message = std::format("Symbol with name '{}' already exists and cannot be shadowed", identifier),
            });
        }

        Scope& scope = scopes[module.current_scope_id.value];
        const SymbolId symbol_id{.value = static_cast<uint32_t>(symbols.size())};
        scope.contained_symbols.emplace(identifier_id, symbol_id);
        Symbol* symbol = symbol_allocator.allocate<VariableSymbol>(symbol_id, module_id, scope.id, type_id, identifier_id);
        symbols.push_back(symbol);
        return symbol_id;
    }

    // clang-format off
    std::expected<SymbolId, Diagnostic> SymbolTable::create_prototype(ModuleId module_id,
        TypeId return_type_id,
        StringId identifier_id,
        LinkageKind linkage_kind,
        std::vector<TypeId> parameter_type_ids,
        std::vector<StringId> parameter_type_identifier_ids,
        bool is_variadic,
        SymbolId type_symbol_id,
        bool is_builtin)
    {
        // clang-format on
        KPL_ASSERT_THAT(module_id.value < modules.size(), "Module count: {}, received id: {}", modules.size(), module_id.value);
        KPL_ASSERT_THAT(return_type_id != TypeId::invalid());
        KPL_ASSERT_THAT(identifier_id != StringId::invalid());
        KPL_ASSERT_THAT(parameter_type_ids.size() == parameter_type_identifier_ids.size());
        if (is_builtin) {
            KPL_ASSERT_THAT(!is_variadic);
        }
        Module& module = modules[module_id.value];
        KPL_ASSERT_THAT(module.current_scope_id.value < scopes.size(), "Scope count: {}, received id: {}", scopes.size(), module.current_scope_id.value);
        KPL_ASSERT_THAT(module.current_scope_id == module.scope_ids.front()); // Prototypes can only be defined on the top level
        TypeId object_type_id;
        if (type_symbol_id != SymbolId::invalid()) {
            const TypeSymbol* type_symbol = static_cast<const TypeSymbol*>(lookup(type_symbol_id));
            object_type_id = type_symbol->type_id;
            KPL_ASSERT_THAT(!is_extern_linkage_kind(type_symbol->linkage_kind));
            const SpecialMethodKind special_method_kind = get_special_method_kind(identifier_id);
            if (special_method_kind == SpecialMethodKind::None) {
                // Ensure that methods aren't exported when the type isn't exported
                if (is_export_linkage_kind(linkage_kind) && !is_export_linkage_kind(type_symbol->linkage_kind)) {
                    const std::string message = std::format("Method cannot be exported because its type ('{}') isn't exported",
                        StringPool::get().lookup(type_symbol->identifier_id));
                    return std::unexpected(Diagnostic{DiagnosticCode::MismatchingLinkageKind, std::move(message)});
                }
            } else {
                // Check if special method is already implemented
                for (SymbolId method_symbol_id : type_symbol->method_symbol_ids) {
                    const PrototypeSymbol* method_symbol = static_cast<const PrototypeSymbol*>(lookup(method_symbol_id));
                    if (method_symbol->identifier_id == identifier_id && method_symbol->parameter_type_ids == parameter_type_ids) {
                        const Module* method_module = lookup(method_symbol->module_id);
                        // This isn't the best diagnostic message because the module will change depending on which file is compiled first
                        // It would be ideal to list all available candidates, however,
                        // since the user can implement a special method n times it would be difficult to create a single list of all candidates
                        return std::unexpected(Diagnostic{
                            .code = DiagnosticCode::SymbolAlreadyExists,
                            .message = std::format("{} with signature '{}' is already implemented for type '{}' (first encountered implementation is in module '{}')",
                                special_method_kind == SpecialMethodKind::Cast ? "Cast" : "Operator",
                                get_prototype_signature(identifier_id, parameter_type_ids, is_variadic, type_table),
                                StringPool::get().lookup(type_symbol->identifier_id),
                                StringPool::get().lookup(method_module->full_identifier_id)),
                        });
                    }
                }

                // Ensure that special method has the same linkage kind as the type
                const bool is_export_linkage = is_export_linkage_kind(linkage_kind);
                if (is_export_linkage != is_export_linkage_kind(type_symbol->linkage_kind)) {
                    std::string message;
                    if (is_export_linkage) {
                        message = std::format("{} cannot be exported because its type ('{}') isn't exported",
                            special_method_kind == SpecialMethodKind::Cast ? "Cast" : "Operator",
                            StringPool::get().lookup(type_symbol->identifier_id));
                    } else {
                        message = std::format("{} needs to be exported because its type ('{}') is exported",
                            special_method_kind == SpecialMethodKind::Cast ? "Cast" : "Operator",
                            StringPool::get().lookup(type_symbol->identifier_id));
                    }
                    return std::unexpected(Diagnostic{DiagnosticCode::MismatchingLinkageKind, std::move(message)});
                }
            }
        } else {
            // Check if prototype already exists
            const auto found_symbol = find_symbols_of_kinds(module_id, identifier_id, all_symbol_kinds, false, false, true);
            KPL_ASSERT_THAT(found_symbol.has_value());
            const std::vector<Symbol*> existing_symbols = found_symbol.value();
            if (!existing_symbols.empty()) {
                const std::string& identifier = StringPool::get().lookup(identifier_id);
                const std::string& module_identifier = StringPool::get().lookup(module.full_identifier_id);
                for (const Symbol* existing_symbol : existing_symbols) {
                    if (existing_symbol->get_symbol_kind() != SymbolKind::Prototype) {
                        return std::unexpected(Diagnostic{
                            .code = DiagnosticCode::SymbolAlreadyExists,
                            .message = std::format("Symbol with name '{}' already exists in module '{}'", identifier, module_identifier),
                        });
                    }
                    const PrototypeSymbol* existing_prototype_symbol = static_cast<const PrototypeSymbol*>(existing_symbol);
                    if (existing_prototype_symbol->parameter_type_ids == parameter_type_ids && existing_prototype_symbol->is_variadic == is_variadic) {
                        const std::string message = std::format("Prototype with signature '{}' already exists in module '{}'",
                            get_prototype_signature(identifier_id, parameter_type_ids, is_variadic, type_table),
                            module_identifier);
                        return std::unexpected(Diagnostic{.code = DiagnosticCode::SymbolAlreadyExists, .message = std::move(message)});
                    }
                }
            }
        }

        Scope& scope = scopes[module.current_scope_id.value];
        const SymbolId symbol_id{.value = static_cast<uint32_t>(symbols.size())};
        auto it = scope.contained_symbols.find(identifier_id);
        if (it == scope.contained_symbols.end()) {
            scope.contained_symbols.emplace(identifier_id, std::vector<SymbolId>{symbol_id});
        } else {
            KPL_ASSERT_THAT(std::holds_alternative<std::vector<SymbolId>>(it->second));
            std::get<std::vector<SymbolId>>(it->second).push_back(symbol_id);
        }
        PrototypeSymbol* symbol = symbol_allocator.allocate<PrototypeSymbol>(symbol_id,
            module_id,
            scope.id,
            return_type_id,
            identifier_id,
            linkage_kind,
            std::move(parameter_type_ids),
            object_type_id,
            is_variadic,
            is_builtin);
        if (type_symbol_id != SymbolId::invalid()) {
            KPL_ASSERT_THAT(type_symbol_id.value < symbols.size(), "Symbol count: {}, received id: {}", symbols.size(), type_symbol_id.value);
            TypeSymbol* type_symbol = static_cast<TypeSymbol*>(symbols[type_symbol_id.value]);
            type_symbol->method_symbol_ids.push_back(symbol_id);
        }
        symbols.push_back(symbol);
        return symbol_id;
    }

    Module* SymbolTable::lookup(ModuleId module_id) {
        KPL_ASSERT_THAT(module_id.value < modules.size(), "Module count: {}, received id: {}", modules.size(), module_id.value);
        return &modules[module_id.value];
    }

    Symbol* SymbolTable::lookup(SymbolId symbol_id) {
        KPL_ASSERT_THAT(symbol_id.value < symbols.size(), "Symbol count: {}, received id: {}", symbols.size(), symbol_id.value);
        return symbols[symbol_id.value];
    }

    std::expected<std::vector<Symbol*>, Diagnostic> SymbolTable::find_symbols_of_kind(ModuleId module_id, StringId identifier_id, SymbolKind symbol_kind) {
        KPL_ASSERT_THAT(module_id.value < modules.size(), "Module count: {}, received id: {}", modules.size(), module_id.value);
        KPL_ASSERT_THAT(identifier_id != StringId::invalid());
        return find_symbols_of_kinds(module_id, identifier_id, {symbol_kind}, false, true, false);
    }

    // clang-format off
    std::expected<std::vector<Symbol*>, Diagnostic> SymbolTable::find_symbols_of_kinds(ModuleId module_id,
        StringId identifier_id,
        std::unordered_set<SymbolKind> symbol_kinds)
    {
        // clang-format on
        KPL_ASSERT_THAT(module_id.value < modules.size(), "Module count: {}, received id: {}", modules.size(), module_id.value);
        KPL_ASSERT_THAT(identifier_id != StringId::invalid());
        return find_symbols_of_kinds(module_id, identifier_id, symbol_kinds, false, true, false);
    }

    // clang-format off
    std::expected<std::vector<Symbol*>, Diagnostic> SymbolTable::find_symbols_of_kind(ModuleId module_id,
        const IdentifierPath& module_path,
        StringId identifier_id,
        SymbolKind symbol_kind)
    {
        // clang-format on
        KPL_ASSERT_THAT(module_id.value < modules.size(), "Module count: {}, received id: {}", modules.size(), module_id.value);
        KPL_ASSERT_THAT(!module_path.identifier_parts.empty());
        KPL_ASSERT_THAT(identifier_id != StringId::invalid());
        return find_symbols_of_kinds(module_id, module_path, identifier_id, {symbol_kind});
    }

    // clang-format off
    std::expected<std::vector<Symbol*>, Diagnostic> SymbolTable::find_symbols_of_kinds(ModuleId module_id,
        const IdentifierPath& module_path,
        StringId identifier_id,
        std::unordered_set<SymbolKind> symbol_kinds)
    {
        // clang-format on
        KPL_ASSERT_THAT(module_id.value < modules.size(), "Module count: {}, received id: {}", modules.size(), module_id.value);
        KPL_ASSERT_THAT(!module_path.identifier_parts.empty());
        KPL_ASSERT_THAT(identifier_id != StringId::invalid());
        std::vector<Module*> found_modules;
        Module* fully_qualified_module = find_submodule(get_root_module(), module_path);
        if (fully_qualified_module != nullptr) {
            found_modules.push_back(fully_qualified_module);
        }

        Module& module = modules[module_id.value];
        // Check if submodule of own module
        Module* found_module = find_submodule(&module, module_path);
        if (found_module != nullptr) {
            found_modules.push_back(found_module);
        }
        // Check if submodule of imported module
        for (ModuleId imported_module_id : module.imported_module_ids) {
            KPL_ASSERT_THAT(imported_module_id.value < modules.size(), "Module count: {}, received id: {}", modules.size(), imported_module_id.value);
            Module& imported_module = modules[imported_module_id.value];
            Module* found_module = find_submodule(&imported_module, module_path);
            if (found_module != nullptr) {
                found_modules.push_back(found_module);
            }
        }

        if (found_modules.empty()) {
            return std::unexpected(Diagnostic{
                .code = DiagnosticCode::UnknownModule,
                .message = std::format("Unknown module '{}'", get_full_identifier_from_path(module_path)),
            });
        } else if (found_modules.size() == 1) {
            if (found_modules[0]->id == module_id) {
                return find_symbols_of_kinds(found_modules[0]->id, identifier_id, symbol_kinds, false, false, false);
            } else {
                return find_symbols_of_kinds(found_modules[0]->id, identifier_id, symbol_kinds, true, false, false);
            }
        } else {
            // TODO (improvement): Right now there will always be an error as soon as an ambiguous module path is found,
            // even if the wanted symbol only exists in one module.
            // It would be nice to only report a diagnostic if the symbol actually exists in multiple modules
            const DiagnosticCode diagnostic_code = DiagnosticCode::AmbiguousModulePath;
            std::string message = std::format("Module '{}' refers to multiple modules:\n",
                get_full_identifier_from_path(module_path));
            for (size_t i = 0; i < found_modules.size(); i++) {
                message += std::format("{}  {}) {}",
                    log::get_subline_indent(diagnostic_code),
                    i + 1,
                    StringPool::get().lookup(found_modules[i]->full_identifier_id));
                if (i < found_modules.size() - 1) {
                    message += '\n';
                }
            }
            return std::unexpected(Diagnostic{.code = diagnostic_code, .message = std::move(message)});
        }
    }

    // clang-format off
    std::expected<std::vector<Symbol*>, Diagnostic> SymbolTable::find_symbols_of_kinds(ModuleId module_id,
        StringId identifier_id,
        std::unordered_set<SymbolKind> requested_symbol_kinds,
        bool is_imported_module,
        bool search_imported_modules,
        bool is_recursive_search)
    {
        // clang-format on
        KPL_ASSERT_THAT(module_id.value < modules.size(), "Module count: {}, received id: {}", modules.size(), module_id.value);
        KPL_ASSERT_THAT(identifier_id != StringId::invalid());
        const Module& module = modules[module_id.value];

        KPL_ASSERT_THAT(module.current_scope_id.value < scopes.size(), "Scope count: {}, received id: {}", scopes.size(), module.current_scope_id.value);
        Scope* scope = &scopes[module.current_scope_id.value];
        std::unordered_map<ModuleId, std::vector<Symbol*>> candidate_symbol_map;
        while (true) {
            KPL_ASSERT_NOT_NULLPTR(scope);
            const auto scope_it = scope->contained_symbols.find(identifier_id);
            if (scope_it != scope->contained_symbols.end()) {
                std::vector<Symbol*> symbols = std::visit(
                    ScopeEntryVisitHandler{
                        .symbol_table = this,
                        .is_imported_module = is_imported_module,
                    },
                    scope_it->second);
                if (!symbols.empty()) {
                    auto result_it = candidate_symbol_map.find(module_id);
                    if (result_it == candidate_symbol_map.end()) {
                        candidate_symbol_map.emplace(module_id, std::move(symbols));
                    } else {
                        result_it->second.insert(result_it->second.end(), std::make_move_iterator(symbols.begin()), std::make_move_iterator(symbols.end()));
                    }
                }
            }

            if (scope->parent_id == ScopeId::invalid()) {
                break;
            }
            KPL_ASSERT_THAT(scope->parent_id.value < scopes.size(), "Scope count: {}, received id: {}", scopes.size(), scope->parent_id.value);
            scope = &scopes[scope->parent_id.value];
        }

        if (search_imported_modules) {
            for (ModuleId imported_module_id : module.imported_module_ids) {
                KPL_ASSERT_THAT(imported_module_id.value < modules.size(),
                    "Module count: {}, received id: {}",
                    modules.size(),
                    imported_module_id.value);
                // If recursive imports are wanted, the second false here needs to be changed to true
                const auto imported_candidate_symbols = find_symbols_of_kinds(imported_module_id, identifier_id, requested_symbol_kinds, true, false, true);
                KPL_ASSERT_THAT(imported_candidate_symbols.has_value()); // find only returns a diagnostic if imported symbols are searched
                // Every found symbol is of the same kind, so only checking if the first symbol kind is correct is enough
                // This is the case because every imported symbol only searches itself, which means it can either find
                // - Exactly one variable with the given identifier
                // - Exactly one type with the given identifier
                // - Multiple prototypes with the given identifier
                if (!imported_candidate_symbols.value().empty()) {
                    candidate_symbol_map.emplace(imported_module_id, std::move(imported_candidate_symbols.value()));
                }
            }
        }

        if (candidate_symbol_map.empty()) {
            return {};
        }

        // Move all found candidates into one list for further processing
        std::vector<Symbol*> result;
        for (const auto& [module_id, candidate_symbols] : candidate_symbol_map) {
            result.insert(result.end(), std::make_move_iterator(candidate_symbols.begin()), std::make_move_iterator(candidate_symbols.end()));
        }

        // Recursive searches are part of larger searches, so they should just accumulate the candidate symbols and don't report a diagnostic
        if (is_recursive_search) {
            return result;
        }

        // If the searched identifier is found in at least one module, it's potentially ambiguous
        // The expection to this rule are overloadable symbols, which means that the identifier is allowed to match multiple prototype symbols
        const bool any_symbol_kind_requested = requested_symbol_kinds == all_symbol_kinds;
        std::unordered_set<SymbolKind> found_candidate_symbol_kinds;
        bool ambiguous_symbols_found = false;
        for (const Symbol* candidate_symbol : result) {
            const SymbolKind candidate_symbol_kind = candidate_symbol->get_symbol_kind();
            if (!requested_symbol_kinds.contains(candidate_symbol_kind) && !any_symbol_kind_requested) {
                ambiguous_symbols_found = true;
            }
            if (found_candidate_symbol_kinds.contains(candidate_symbol_kind)) {
                if (!is_overloadable_symbol(candidate_symbol_kind)) {
                    ambiguous_symbols_found = true;
                }
            } else {
                found_candidate_symbol_kinds.emplace(candidate_symbol_kind);
            }
        }

        // No ambiguous symbols found -> return all of them
        if (!ambiguous_symbols_found) {
            return result;
        }

        // Ambiguous symbols found -> return diagnostic
        const DiagnosticCode diagnostic_code = DiagnosticCode::AmbiguousSymbolImport;
        std::string message = std::format("Identifier '{}' refers to multiple symbols:\n", StringPool::get().lookup(identifier_id));
        message += get_candidate_symbol_diagnostic_list(result, true, true, module_id, *this, type_table);
        const Module& imported_module = modules[candidate_symbol_map.begin()->first.value];
        message += std::format("\n{}Use the fully qualified name of a candidate (e. g. '{}::{}...')",
            log::get_subline_indent(diagnostic_code),
            StringPool::get().lookup(imported_module.full_identifier_id),
            StringPool::get().lookup(identifier_id));
        return std::unexpected(Diagnostic{.code = diagnostic_code, .message = std::move(message)});
    }

    void SymbolTable::open_scope(ModuleId module_id, ScopeKind scope_kind) {
        KPL_ASSERT_THAT(module_id.value < modules.size(), "Module count: {}, received id: {}", modules.size(), module_id.value);
        const ScopeId scope_id = {.value = static_cast<uint32_t>(scopes.size())};
        Module& module = modules[module_id.value];
        // This check is theoretically not needed because module.current_scope_id is ScopeId::invalid() if no scope exists in the module
        // But do it like this because it's more explicit
        if (module.scope_ids.empty()) {
            scopes.emplace_back(scope_id, ScopeId::invalid(), scope_kind, std::unordered_map<StringId, ScopeEntry>{});
        } else {
            scopes.emplace_back(scope_id, module.current_scope_id, scope_kind, std::unordered_map<StringId, ScopeEntry>{});
        }
        module.scope_ids.push_back(scope_id);
        module.current_scope_id = scope_id;
    }

    void SymbolTable::close_scope(ModuleId module_id) {
        KPL_ASSERT_THAT(module_id.value < modules.size(), "Module count: {}, received id: {}", modules.size(), module_id.value);
        Module& module = modules[module_id.value];
        KPL_ASSERT_THAT(module.current_scope_id.value < scopes.size(), "Scope count: {}, received id: {}", scopes.size(), module.current_scope_id.value);
        const Scope& scope = scopes[module.current_scope_id.value];
        KPL_ASSERT_THAT(scope.parent_id.value < scopes.size(), "Scope count: {}, received id: {}", scopes.size(), scope.parent_id.value);
        module.current_scope_id = scope.parent_id;
    }

    // TODO (improvement): We can avoid searching through all imported symbols by storing the modules that see a symbol in the symbol
    bool SymbolTable::is_symbol_visible_in_module(ModuleId module_id, SymbolId symbol_id) {
        KPL_ASSERT_THAT(module_id.value < modules.size(), "Module count: {}, received id: {}", modules.size(), module_id.value);
        KPL_ASSERT_THAT(symbol_id.value < symbols.size(), "Symbol count: {}, received id: {}", symbols.size(), symbol_id.value);
        const Symbol* symbol = symbols[symbol_id.value];
        if (symbol->module_id != module_id && !is_export_linkage_kind(symbol->linkage_kind)) {
            return false;
        }
        if (symbol->module_id == get_global_module()->id) {
            return true;
        }

        auto scope_entry_visit_handler = [symbol_id](const auto& scope_entry_value) -> bool {
            using ValueType = std::decay_t<decltype(scope_entry_value)>;
            if constexpr (std::is_same_v<ValueType, SymbolId>) {
                return scope_entry_value == symbol_id;
            } else if constexpr (std::is_same_v<ValueType, std::vector<SymbolId>>) {
                for (SymbolId scope_entry_symbol_id : scope_entry_value) {
                    if (scope_entry_symbol_id == symbol_id) {
                        return true;
                    }
                }
                return false;
            }
            KPL_ASSERT_UNREACHABLE("Missing visit implementation for ScopeEntry '{}'", typeid(scope_entry_value).name());
        };

        // Search own module
        const Module& module = modules[module_id.value];
        const Scope& module_scope = scopes[module.scope_ids.begin()->value];
        for (const auto& [identifier_id, scope_entry] : module_scope.contained_symbols) {
            const bool result = std::visit(scope_entry_visit_handler, scope_entry);
            if (result) {
                return true;
            }
        }

        // Search imported modules
        for (ModuleId imported_module_id : module.imported_module_ids) {
            KPL_ASSERT_THAT(imported_module_id.value < modules.size(), "Module count: {}, received id: {}", modules.size(), imported_module_id.value);
            const Module& imported_module = modules[imported_module_id.value];
            const Scope& imported_module_scope = scopes[imported_module.scope_ids.begin()->value];
            for (const auto& [identifier_id, scope_entry] : imported_module_scope.contained_symbols) {
                const bool result = std::visit(scope_entry_visit_handler, scope_entry);
                if (result && is_export_linkage_kind(symbol->linkage_kind)) {
                    return true;
                }
            }
        }
        return false;
    }

    Module* SymbolTable::find_submodule(Module* parent_module, const IdentifierPath& module_path) {
        KPL_ASSERT_NOT_NULLPTR(parent_module);
        KPL_ASSERT_THAT(!module_path.identifier_parts.empty());
        Module* result = parent_module;
        for (const IdentifierPathPart& identifier_part : module_path.identifier_parts) {
            KPL_ASSERT_THAT(identifier_part.identifier_id != StringId::invalid());
            const auto it = result->submodule_ids.find(identifier_part.identifier_id);
            if (it == result->submodule_ids.end()) {
                return nullptr;
            } else {
                result = &modules[it->second.value];
            }
        }
        if (result == parent_module) {
            return nullptr;
        }
        return result;
    }

    Module* SymbolTable::get_global_module() {
        KPL_ASSERT_THAT(modules.size() > 1);
        return &modules[1];
    }

    Module* SymbolTable::get_root_module() {
        KPL_ASSERT_THAT(!modules.empty());
        return &modules.front();
    }

    SpecialMethodKind SymbolTable::get_special_method_kind(StringId prototype_identifier_id) const {
        KPL_ASSERT_THAT(prototype_identifier_id != StringId::invalid());
        const StringId method_identifier_id = get_method_identifier_id_of_prototype(prototype_identifier_id);
        const auto binary_operator_kind = get_binary_operator_kind_from_identifier_id(method_identifier_id);
        const auto unary_operator_kind = get_unary_operator_kind_from_identifier_id(method_identifier_id);
        if (binary_operator_kind.has_value() || unary_operator_kind.has_value()) {
            return SpecialMethodKind::Operator;
        } else if (method_identifier_id == constants::cast_identifier_id) {
            return SpecialMethodKind::Cast;
        }
        return SpecialMethodKind::None;
    }
}
