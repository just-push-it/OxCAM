// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/document/Folders.hpp"

#include <algorithm>
#include <functional>
#include <map>
#include <set>
#include <utility>

namespace ocam::document {

namespace {

using Container = std::optional<Uuid>;

/// The folders' parents as the tree takes them: a parent the setup does not have, or one that
/// would put the folder inside itself, is the top level.
std::map<Uuid, Container> parents(const Setup& setup) {
    std::map<Uuid, const OperationFolder*> byId;
    for (const OperationFolder& f : setup.folders) {
        byId.emplace(f.id, &f);
    }
    std::map<Uuid, Container> result;
    for (const OperationFolder& f : setup.folders) {
        Container parent = f.parent && byId.contains(*f.parent) ? f.parent : std::nullopt;
        // Up from the parent: back at the folder (within as many steps as there are folders) is
        // a loop.
        Container up = parent;
        for (std::size_t steps = 0; up && steps <= setup.folders.size(); ++steps) {
            if (*up == f.id) {
                parent.reset();
                break;
            }
            const OperationFolder* next = byId.at(*up);
            up = next->parent && byId.contains(*next->parent) ? next->parent : std::nullopt;
        }
        result.emplace(f.id, parent);
    }
    // A loop cut at one of its folders may still leave the others pointing round it: cut those
    // whose chain does not reach the top.
    for (auto& [id, parent] : result) {
        Container up = parent;
        std::size_t steps = 0;
        while (up && steps++ <= result.size()) {
            up = result.at(*up);
        }
        if (up) {
            parent.reset();
        }
    }
    return result;
}

Container operationFolder(const Operation& op, const std::map<Uuid, Container>& parentOf) {
    return op.folder && parentOf.contains(*op.folder) ? op.folder : std::nullopt;
}

void flatten(const std::vector<SetupItem>& items, std::vector<Uuid>& operations) {
    for (const SetupItem& item : items) {
        if (item.isFolder) {
            flatten(item.items, operations);
        } else {
            operations.push_back(item.id);
        }
    }
}

const SetupItem* findItem(const std::vector<SetupItem>& items, const Uuid& id) {
    for (const SetupItem& item : items) {
        if (item.id == id) {
            return &item;
        }
        if (const SetupItem* inner = findItem(item.items, id)) {
            return inner;
        }
    }
    return nullptr;
}

/// Counts the operations before `id` in tree order; true once found.
bool countBefore(const std::vector<SetupItem>& items, const Uuid& id, std::size_t& count) {
    for (const SetupItem& item : items) {
        if (item.id == id) {
            return true;
        }
        if (item.isFolder) {
            if (countBefore(item.items, id, count)) {
                return true;
            }
        } else {
            ++count;
        }
    }
    return false;
}

} // namespace

std::vector<SetupItem> setupTree(const Setup& setup) {
    const std::map<Uuid, Container> parentOf = parents(setup);
    // Where each folder's first operation is (its own or one of a folder inside it).
    std::map<Uuid, std::size_t> first;
    for (std::size_t i = 0; i < setup.operations.size(); ++i) {
        for (Container f = operationFolder(setup.operations[i], parentOf); f; f = parentOf.at(*f)) {
            if (!first.emplace(*f, i).second) {
                break; // and so are its parents
            }
        }
    }
    std::function<std::vector<SetupItem>(const Container&)> build =
        [&](const Container& container) {
            std::vector<std::pair<std::size_t, SetupItem>> keyed;
            for (std::size_t i = 0; i < setup.operations.size(); ++i) {
                if (operationFolder(setup.operations[i], parentOf) == container) {
                    keyed.emplace_back(i, SetupItem{false, setup.operations[i].id, {}});
                }
            }
            for (const OperationFolder& f : setup.folders) {
                if (const auto at = first.find(f.id);
                    at != first.end() && parentOf.at(f.id) == container) {
                    keyed.emplace_back(at->second, SetupItem{true, f.id, build(f.id)});
                }
            }
            std::stable_sort(keyed.begin(), keyed.end(),
                             [](const auto& a, const auto& b) { return a.first < b.first; });
            std::vector<SetupItem> items;
            items.reserve(keyed.size());
            for (auto& [key, item] : keyed) {
                items.push_back(std::move(item));
            }
            // The empty folders, in front of their `before` where it is here, else at the end. One
            // whose `before` is another empty folder waits for that one to be placed, whichever
            // comes first in the setup's list.
            std::vector<const OperationFolder*> pending;
            for (const OperationFolder& f : setup.folders) {
                if (!first.contains(f.id) && parentOf.at(f.id) == container) {
                    pending.push_back(&f);
                }
            }
            for (bool placed = true; placed && !pending.empty();) {
                placed = false;
                for (auto it = pending.begin(); it != pending.end();) {
                    const OperationFolder& f = **it;
                    auto at = items.end();
                    if (f.before) {
                        at = std::find_if(items.begin(), items.end(), [&](const SetupItem& item) {
                            return item.id == *f.before;
                        });
                        const bool waits =
                            at == items.end() && std::any_of(pending.begin(), pending.end(),
                                                             [&](const OperationFolder* other) {
                                                                 return other->id == *f.before &&
                                                                        other != &f;
                                                             });
                        if (waits) {
                            ++it;
                            continue;
                        }
                    }
                    items.insert(at, SetupItem{true, f.id, build(f.id)});
                    it = pending.erase(it);
                    placed = true;
                }
            }
            for (const OperationFolder* f : pending) { // in front of one another: at the end
                items.push_back(SetupItem{true, f->id, build(f->id)});
            }
            return items;
        };
    return build(std::nullopt);
}

bool normalizeFolders(Setup& setup) {
    bool changed = false;
    if (setup.folders.empty()) {
        for (Operation& op : setup.operations) {
            if (op.folder) {
                op.folder.reset();
                changed = true;
            }
        }
        return changed;
    }
    const std::map<Uuid, Container> parentOf = parents(setup);
    for (OperationFolder& f : setup.folders) {
        if (f.parent != parentOf.at(f.id)) {
            f.parent = parentOf.at(f.id);
            changed = true;
        }
    }
    std::map<Uuid, bool> holds; // folders that hold operations (theirs or of folders in them)
    for (Operation& op : setup.operations) {
        if (op.folder && !parentOf.contains(*op.folder)) {
            op.folder.reset();
            changed = true;
        }
        for (Container f = op.folder; f; f = parentOf.at(*f)) {
            holds[*f] = true;
        }
    }
    for (OperationFolder& f : setup.folders) {
        if (f.before && holds.contains(f.id)) {
            f.before.reset();
            changed = true;
        }
    }
    std::vector<Uuid> order;
    order.reserve(setup.operations.size());
    flatten(setupTree(setup), order);
    bool same = order.size() == setup.operations.size();
    for (std::size_t i = 0; same && i < order.size(); ++i) {
        same = setup.operations[i].id == order[i];
    }
    if (!same) {
        std::map<Uuid, std::size_t> rank;
        for (std::size_t i = 0; i < order.size(); ++i) {
            rank.emplace(order[i], i);
        }
        std::stable_sort(setup.operations.begin(), setup.operations.end(),
                         [&](const Operation& a, const Operation& b) {
                             const auto ra = rank.find(a.id);
                             const auto rb = rank.find(b.id);
                             const std::size_t ka = ra == rank.end() ? order.size() : ra->second;
                             const std::size_t kb = rb == rank.end() ? order.size() : rb->second;
                             return ka < kb;
                         });
        changed = true;
    }
    return changed;
}

namespace {

/// The folders that hold operations (theirs or of folders in them).
void holding(const std::vector<SetupItem>& items, std::set<Uuid>& out, bool& any) {
    for (const SetupItem& item : items) {
        if (item.isFolder) {
            bool inner = false;
            holding(item.items, out, inner);
            if (inner) {
                out.insert(item.id);
                any = true;
            }
        } else {
            any = true;
        }
    }
}

/// The items `id` is among (the top level or a folder's), or nullptr.
const std::vector<SetupItem>* siblings(const std::vector<SetupItem>& items, const Uuid& id) {
    for (const SetupItem& item : items) {
        if (item.id == id) {
            return &items;
        }
        if (const auto* inner = siblings(item.items, id)) {
            return inner;
        }
    }
    return nullptr;
}

} // namespace

void keepEmptiedFolders(const Setup& was, Setup& setup) {
    if (setup.folders.empty() || was.folders.empty()) {
        return;
    }
    const std::vector<SetupItem> before = setupTree(was);
    const std::vector<SetupItem> after = setupTree(setup);
    std::set<Uuid> heldBefore;
    std::set<Uuid> heldAfter;
    bool any = false;
    holding(before, heldBefore, any);
    holding(after, heldAfter, any);
    for (OperationFolder& f : setup.folders) {
        if (f.before || !heldBefore.contains(f.id) || heldAfter.contains(f.id)) {
            continue;
        }
        const std::vector<SetupItem>* items = siblings(before, f.id);
        if (!items) {
            continue;
        }
        const std::optional<Uuid> container = containerOf(setup, f.id);
        bool seen = false;
        for (const SetupItem& item : *items) {
            if (seen && siblings(after, item.id) && containerOf(setup, item.id) == container) {
                f.before = item.id;
                break;
            }
            seen = seen || item.id == f.id;
        }
    }
}

const OperationFolder* findFolder(const Setup& setup, const Uuid& id) {
    const auto it = std::find_if(setup.folders.begin(), setup.folders.end(),
                                 [&](const OperationFolder& f) { return f.id == id; });
    return it == setup.folders.end() ? nullptr : &*it;
}

OperationFolder* findFolder(Setup& setup, const Uuid& id) {
    return const_cast<OperationFolder*>(findFolder(std::as_const(setup), id));
}

bool isWithin(const Setup& setup, const std::optional<Uuid>& item, const Uuid& folder) {
    const std::map<Uuid, Container> parentOf = parents(setup);
    for (Container f = item; f;) {
        if (*f == folder) {
            return true;
        }
        const auto it = parentOf.find(*f);
        f = it == parentOf.end() ? std::nullopt : it->second;
    }
    return false;
}

std::vector<Uuid> folderOperations(const Setup& setup, const Uuid& folder) {
    std::vector<Uuid> result;
    const std::vector<SetupItem> tree = setupTree(setup);
    if (const SetupItem* item = findItem(tree, folder); item && item->isFolder) {
        flatten(item->items, result);
    }
    return result;
}

std::vector<Uuid> folderAndInner(const Setup& setup, const Uuid& folder) {
    std::vector<Uuid> result;
    const std::vector<SetupItem> tree = setupTree(setup);
    std::function<void(const SetupItem&)> collect = [&](const SetupItem& item) {
        result.push_back(item.id);
        for (const SetupItem& inner : item.items) {
            if (inner.isFolder) {
                collect(inner);
            }
        }
    };
    if (const SetupItem* item = findItem(tree, folder); item && item->isFolder) {
        collect(*item);
    }
    return result;
}

std::optional<Uuid> containerOf(const Setup& setup, const Uuid& item) {
    const std::map<Uuid, Container> parentOf = parents(setup);
    if (const auto it = parentOf.find(item); it != parentOf.end()) {
        return it->second;
    }
    for (const Operation& op : setup.operations) {
        if (op.id == item) {
            return operationFolder(op, parentOf);
        }
    }
    return std::nullopt;
}

std::optional<Uuid> itemAfter(const Setup& setup, const Uuid& item, const std::vector<Uuid>& skip) {
    const std::vector<SetupItem> tree = setupTree(setup);
    const std::vector<SetupItem>* items = siblings(tree, item);
    if (!items) {
        return std::nullopt;
    }
    bool seen = false;
    for (const SetupItem& other : *items) {
        if (seen && std::find(skip.begin(), skip.end(), other.id) == skip.end()) {
            return other.id;
        }
        seen = seen || other.id == item;
    }
    return std::nullopt;
}

std::optional<std::size_t> operationsBefore(const Setup& setup, const Uuid& item) {
    std::size_t count = 0;
    if (!countBefore(setupTree(setup), item, count)) {
        return std::nullopt;
    }
    return count;
}

std::vector<Uuid> treeOrder(const Setup& setup) {
    std::vector<Uuid> result;
    std::function<void(const std::vector<SetupItem>&)> walk =
        [&](const std::vector<SetupItem>& items) {
            for (const SetupItem& item : items) {
                result.push_back(item.id);
                walk(item.items);
            }
        };
    walk(setupTree(setup));
    return result;
}

} // namespace ocam::document
