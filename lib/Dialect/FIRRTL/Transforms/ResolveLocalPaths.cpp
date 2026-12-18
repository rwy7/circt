//===- ResolveLocalPaths.cpp - Resolve paths to local symbols ---*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "PathResolution.h"
#include "circt/Dialect/FIRRTL/FIRRTLOps.h"
#include "circt/Dialect/FIRRTL/FIRRTLUtils.h"
#include "circt/Dialect/FIRRTL/Passes.h"
#include "mlir/Pass/Pass.h"

namespace circt::firrtl {
#define GEN_PASS_DEF_RESOLVELOCALPATHS
#include "circt/Dialect/FIRRTL/Passes.h.inc"
} // namespace circt::firrtl

using namespace circt;
using namespace firrtl;

namespace {
struct ResolveLocalPathsPass
    : public impl::ResolveLocalPathsBase<ResolveLocalPathsPass> {
  void runOnOperation() override;
};

struct Tracker {
  AnnoTarget target;
  Annotation annotation;
  InstanceRecord *instance;

  AnnoTarget getTarget() const {
    if (instance)
      return OpAnnoTarget(instance->getInstance());
    return target;
  }
};
} // end anonymous namespace

void ResolveLocalPathsPass::runOnOperation() {
  auto circuit = getOperation();
  auto &instanceGraph = getAnalysis<InstanceGraph>();
  SymbolTable symbols(circuit);
  CircuitTargetCache targets;
  hw::InnerSymbolNamespaceCollection innerNamespaces;
  DenseMap<Operation *, Namespace> portNamespaces;
  SmallVector<Operation *> paths;
  DenseSet<DistinctAttr> legacyIDs;
  circuit.walk([&](Operation *op) {
    if (auto legacy = dyn_cast<PathOp>(op)) {
      legacyIDs.insert(legacy.getTarget());
      paths.push_back(op);
    } else if (isa<UnresolvedPathOp>(op)) {
      paths.push_back(op);
    }
  });

  // Instance records survive port insertion, unlike the operations they hold.
  DenseMap<hw::InnerRefAttr, InstanceRecord *> instancesBySymbol;
  DenseMap<DistinctAttr, SmallVector<Tracker, 1>> trackers;
  if (!legacyIDs.empty()) {
    DenseMap<Operation *, InstanceRecord *> instances;
    for (auto *node : instanceGraph)
      for (auto *use : node->uses())
        if (auto inst = use->getInstance<InstanceOp>()) {
          instances[inst] = use;
          if (auto sym = hw::InnerSymbolTable::getInnerSymbol(inst))
            instancesBySymbol[hw::InnerRefAttr::get(
                use->getParent()->getModule().getModuleNameAttr(), sym)] = use;
        }

    auto collect = [&](AnnoTarget target) {
      for (auto anno : target.getAnnotations())
        if (anno.isClass("circt.tracker"))
          if (auto id = anno.getMember<DistinctAttr>("id");
              id && legacyIDs.contains(id))
            trackers[id].push_back(
                {target, anno, instances.lookup(target.getOp())});
    };
    circuit.walk<mlir::WalkOrder::PreOrder>([&](Operation *op) {
      if (auto module = dyn_cast<FModuleLike>(op)) {
        if (isa<ClassOp, ExtClassOp>(module))
          return WalkResult::skip();
        collect(OpAnnoTarget(op));
        for (unsigned i = 0, e = module.getNumPorts(); i != e; ++i)
          collect(PortAnnoTarget(module, i));
      } else if (isa<hw::InnerSymbolOpInterface>(op)) {
        collect(OpAnnoTarget(op));
      }
      return WalkResult::advance();
    });
  }

  auto findHops = [&](Operation *path, FModuleOp owner,
                      const AnnoPathValue &target)
      -> FailureOr<std::optional<SmallVector<InstanceOp>>> {
    auto targetModule = target.ref.getModule();
    auto root = targetModule;
    SmallVector<InstanceOp> hops;
    for (auto inst : llvm::reverse(target.instances)) {
      if (inst.getReferencedModuleNameAttr() != root.getModuleNameAttr()) {
        path->emitOpError("target path does not follow the instance hierarchy");
        return failure();
      }
      hops.push_back(inst);
      root = inst->getParentOfType<FModuleOp>();
    }

    // Count only paths from the owner to the root of the specified suffix.
    // Uses outside the owner's hierarchy do not make the target ambiguous.
    auto *ownerNode = instanceGraph[owner];
    auto *rootNode = instanceGraph[root];
    DenseMap<InstanceGraphNode *, std::pair<unsigned, InstanceRecord *>> routes;
    auto countRoutes = [&](auto &self, InstanceGraphNode *node) -> unsigned {
      if (node == ownerNode)
        return 1;
      if (auto it = routes.find(node); it != routes.end())
        return it->second.first;
      routes.try_emplace(node, 0, nullptr);
      unsigned count = 0;
      InstanceRecord *step = nullptr;
      for (auto *use : node->uses()) {
        unsigned through = self(self, use->getParent());
        if (!through)
          continue;
        count += through;
        step = use;
        if (count >= 2)
          break;
      }
      routes[node] = {count, step};
      return count;
    };
    unsigned count = countRoutes(countRoutes, rootNode);
    if (!count)
      return std::optional<SmallVector<InstanceOp>>();
    if (count != 1) {
      path->emitOpError("target is ambiguous beneath the containing module");
      return failure();
    }
    for (auto *node = rootNode; node != ownerNode;) {
      auto *step = routes.lookup(node).second;
      auto inst = step->getInstance<InstanceOp>();
      if (!inst) {
        path->emitOpError("cannot resolve a path through an instance choice");
        return failure();
      }
      hops.push_back(inst);
      node = step->getParent();
    }
    return std::optional(std::move(hops));
  };

  DenseSet<DistinctAttr> convertedIDs;
  for (auto *path : paths) {
    auto resolve = [&]() -> LogicalResult {
      auto owner = path->getParentOfType<FModuleOp>();
      TargetKind kind;
      AnnoPathValue target;
      SmallVector<InstanceOp> hops;
      auto replaceWithEmpty = [&] {
        OpBuilder builder(path);
        auto empty = EmptyPathOp::create(builder, path->getLoc());
        path->getResult(0).replaceAllUsesWith(empty.getResult());
        path->erase();
        return success();
      };

      auto legacy = dyn_cast<PathOp>(path);
      if (legacy) {
        auto it = trackers.find(legacy.getTarget());
        if (it == trackers.end()) {
          if (failed(verifyDeletedPath(legacy)))
            return failure();
          return replaceWithEmpty();
        }
        // These paths can still be represented by LowerClasses, but cannot be
        // forwarded solely through hardware output ports.
        if (!owner || path->getParentOfType<LayerBlockOp>())
          return success();

        kind = legacy.getTargetKind();
        for (auto &tracker : it->second) {
          AnnoPathValue candidate;
          candidate.ref = tracker.getTarget();
          candidate.fieldIdx = tracker.annotation.getFieldID();
          if (auto name = tracker.annotation.getMember<FlatSymbolRefAttr>(
                  "circt.nonlocal")) {
            auto hierPath = symbols.lookup<hw::HierPathOp>(name.getValue());
            if (!hierPath)
              return candidate.ref.getOp()->emitError(
                  "annotation does not point at a HierPathOp");
            // As in LowerClasses, the tracker supplies the leaf. Walk the
            // explicit instance suffix back to the owner, ignoring any prefix
            // above it.
            if (candidate.ref.getModule() != owner)
              for (auto fragment : llvm::reverse(
                       hierPath.getNamepath().getValue().drop_back())) {
                auto ref = dyn_cast<hw::InnerRefAttr>(fragment);
                auto *record = ref ? instancesBySymbol.lookup(ref) : nullptr;
                if (!record)
                  return path->emitOpError(
                      "nonlocal tracker path does not name an instance");
                candidate.instances.push_back(
                    record->getInstance<InstanceOp>());
                if (record->getParent()->getModule() == owner)
                  break;
              }
            std::reverse(candidate.instances.begin(),
                         candidate.instances.end());
          }
          auto route = findHops(path, owner, candidate);
          if (failed(route))
            return failure();
          // LowerClasses can use an alternate base path for these targets.
          if (!*route)
            return success();
          if (target.ref &&
              (target.ref != candidate.ref ||
               target.fieldIdx != candidate.fieldIdx || hops != **route))
            return path->emitOpError("path identifier already found, paths "
                                     "must resolve to a unique target");
          target = std::move(candidate);
          hops = std::move(**route);
        }
      } else {
        auto spelling = cast<UnresolvedPathOp>(path).getTarget();
        auto parsed = parsePathTargetKind(path->getLoc(), spelling);
        if (failed(parsed))
          return failure();
        if (!*parsed)
          return replaceWithEmpty();
        kind = **parsed;
        if (path->getParentOfType<ClassOp>())
          return success();
        if (!owner || path->getParentOfType<LayerBlockOp>())
          return path->emitOpError(
              "must be in a hardware module outside layers");
        auto tokens = tokenizePath(spelling);
        if (!tokens || tokens->module.empty() ||
            (tokens->name.empty() && !tokens->component.empty()))
          return path->emitOpError(
              "expected an OM path to a target in a module");
        auto resolved = resolveEntities(*tokens, circuit, symbols, targets);
        if (!resolved)
          return failure();
        target = std::move(*resolved);
        auto route = findHops(path, owner, target);
        if (failed(route))
          return failure();
        if (!*route)
          return path->emitOpError(
              "target is not beneath the containing module");
        hops = std::move(**route);
      }

      auto targetModule = target.ref.getModule();

      // A module occurrence is represented by its instance declaration.
      if (target.isOpOfType<FModuleLike>() && !hops.empty()) {
        auto inst = hops.front();
        target.ref = OpAnnoTarget(inst);
        targetModule = inst->getParentOfType<FModuleOp>();
        hops.erase(hops.begin());
      }
      auto module = dyn_cast<FModuleOp>(*targetModule);
      auto *targetOp = target.ref.getOp();
      auto port = dyn_cast<PortAnnoTarget>(target.ref);
      if (kind == TargetKind::Instance &&
          (port || !isa<InstanceOp, FModuleLike>(targetOp)))
        return path->emitOpError("invalid target for instance path");
      // A port of an external module or a module targeting itself has no
      // declaration in a hardware module body where we can materialize a path.
      if (!module || target.isOpOfType<FModuleLike>())
        return success();
      if (port ? targetOp != module.getOperation()
               : !isa<hw::InnerSymbolOpInterface>(targetOp))
        return path->emitOpError("target cannot be named by an inner symbol");
      if (targetOp->getParentOfType<LayerBlockOp>())
        return path->emitOpError(
            "cannot resolve a path to a declaration in a layer");
      if (failed(verifyPathTargetType(
              target, [&](StringRef message, Type type) -> LogicalResult {
                return path->emitOpError("cannot ") << message << type;
              })))
        return failure();

      auto *node = instanceGraph[module];
      for (auto inst : hops) {
        if (inst->getBlock() !=
            inst->getParentOfType<FModuleOp>().getBodyBlock())
          return path->emitOpError(
              "cannot forward a path through a nested instance");
        if (llvm::any_of(node->uses(), [](InstanceRecord *use) {
              return !use->getInstance<InstanceOp>();
            }))
          return path->emitOpError(
              "cannot add a path port to an instance choice");
        node = instanceGraph[inst->getParentOfType<FModuleOp>()];
      }

      auto symTarget =
          port ? hw::InnerSymTarget(port.getPortNo(), module, target.fieldIdx)
               : hw::InnerSymTarget(targetOp, target.fieldIdx);
      auto sym =
          getOrAddInnerSym(symTarget, [&]() -> hw::InnerSymbolNamespace & {
            return innerNamespaces[module];
          });
      OpBuilder builder = OpBuilder::atBlockBegin(module.getBodyBlock());
      if (!port)
        builder.setInsertionPointAfter(
            module.getBodyBlock()->findAncestorOpInBlock(*targetOp));
      if (kind == TargetKind::DontTouch) {
        auto annotations = target.ref.getAnnotations();
        annotations.addDontTouch();
        target.ref.setAnnotations(annotations);
      }
      Value value = LocalPathOp::create(
          builder, path->getLoc(), FlatSymbolRefAttr::get(sym),
          TargetKindAttr::get(path->getContext(), kind));

      for (auto inst : hops) {
        auto [it, inserted] = portNamespaces.try_emplace(module);
        auto &names = it->second;
        if (inserted) {
          for (auto name : module.getPortNames())
            names.add(cast<StringAttr>(name).getValue());
          module.walk([&](Operation *op) {
            if (auto name = op->getAttrOfType<StringAttr>("name"))
              names.add(name.getValue());
          });
        }
        unsigned index = module.getNumPorts();
        std::pair<unsigned, PortInfo> newPort{
            index,
            {builder.getStringAttr(names.newName("path")),
             value.getType(),
             Direction::Out,
             {},
             path->getLoc()}};
        module.insertPorts(newPort);
        builder.setInsertionPointAfterValue(value);
        PropAssignOp::create(builder, path->getLoc(), module.getArgument(index),
                             value);
        for (auto *use : instanceGraph[module]->uses()) {
          auto old = use->getInstance<InstanceOp>();
          auto clone = old.cloneWithInsertedPortsAndReplaceUses(newPort);
          if (old == inst)
            value = clone->getResult(index);
          instanceGraph.replaceInstance(old, clone);
          targets.replaceOp(old, clone);
          old.erase();
        }
        module = value.getDefiningOp()->getParentOfType<FModuleOp>();
      }

      // The original path may appear before the selected instance.
      auto *definition = value.getDefiningOp();
      auto *anchor = owner.getBodyBlock()->findAncestorOpInBlock(*path);
      if (anchor->isBeforeInBlock(definition))
        definition->moveBefore(anchor);
      if (legacy)
        convertedIDs.insert(legacy.getTarget());
      path->getResult(0).replaceAllUsesWith(value);
      path->erase();
      return success();
    };
    if (failed(resolve()))
      return signalPassFailure();
  }
  // A tracker can be shared with a path that still needs legacy lowering.
  if (!convertedIDs.empty()) {
    circuit.walk([&](PathOp path) { convertedIDs.erase(path.getTarget()); });
    for (auto id : convertedIDs)
      for (auto &tracker : trackers.find(id)->second) {
        auto target = tracker.getTarget();
        auto annotations = target.getAnnotations();
        if (annotations.removeAnnotations([&](Annotation anno) {
              return anno.isClass("circt.tracker") &&
                     anno.getMember<DistinctAttr>("id") == id;
            }))
          target.setAnnotations(annotations);
      }
  }
  markAnalysesPreserved<InstanceGraph>();
}
