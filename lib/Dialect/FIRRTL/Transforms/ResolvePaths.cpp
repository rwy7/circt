//===- ResolvePaths.cpp - Resolve path operations ---------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file contains the ResolvePathsPass.
//
//===----------------------------------------------------------------------===//

#include "PathResolution.h"
#include "circt/Dialect/FIRRTL/FIRRTLOps.h"
#include "circt/Dialect/FIRRTL/FIRRTLUtils.h"
#include "circt/Dialect/FIRRTL/OwningModuleCache.h"
#include "circt/Dialect/FIRRTL/Passes.h"
#include "mlir/Pass/Pass.h"

namespace circt {
namespace firrtl {
#define GEN_PASS_DEF_RESOLVEPATHS
#include "circt/Dialect/FIRRTL/Passes.h.inc"
} // namespace firrtl
} // namespace circt

using namespace circt;
using namespace firrtl;

namespace {
struct PathResolver {
  PathResolver(CircuitOp circuit, InstanceGraph &instanceGraph)
      : circuit(circuit), symbolTable(circuit), instanceGraph(instanceGraph),
        instancePathCache(instanceGraph), hierPathCache(circuit, symbolTable),
        builder(OpBuilder::atBlockBegin(circuit->getBlock())) {}

  /// This function will find the operation targeted and create a hierarchical
  /// path operation if needed. If the target is resolved, the op will either
  /// be a reference to the HierPathOp, or null if no HierPathOp was needed.
  LogicalResult resolveHierPath(Location loc, FModuleOp owningModule,
                                const AnnoPathValue &target,
                                FlatSymbolRefAttr &result) {

    // If the path is empty then this is a local reference and we should not
    // construct a HierPathOp.
    if (target.instances.empty())
      return success();

    // We want to root this path at the top level module, or in the case of an
    // unreachable module, we settle for as high as we can get.
    auto module = target.ref.getModule();
    if (!target.instances.empty())
      module = target.instances.front()->getParentOfType<FModuleLike>();
    auto *node = instanceGraph[module];
    while (true) {
      // If the path is rooted at the owning module, we're done.
      if (node->getModule() == owningModule)
        break;
      // If there are no more parents, then the path op lives in a different
      // hierarchy than the HW object it references, which is an error.
      if (node->noUses())
        return emitError(loc)
               << "unable to resolve path relative to owning module "
               << owningModule.getModuleNameAttr();
      // If there is more than one instance of this module, then the path
      // operation is ambiguous, which is an error.
      if (!node->hasOneUse()) {
        auto diag = emitError(loc) << "unable to uniquely resolve target due "
                                      "to multiple instantiation";
        for (auto *use : node->uses())
          diag.attachNote(use->getInstance().getLoc()) << "instance here";
        return diag;
      }
      node = (*node->usesBegin())->getParent();
    }

    // Transform the instances into a list of FlatSymbolRefs.
    SmallVector<Attribute> insts;
    insts.reserve(target.instances.size());
    llvm::transform(target.instances, std::back_inserter(insts),
                    [&](InstanceOp instance) {
                      return OpAnnoTarget(instance).getNLAReference(
                          namespaces[instance->getParentOfType<FModuleLike>()]);
                    });

    // Push a reference to the current module.
    insts.push_back(
        FlatSymbolRefAttr::get(target.ref.getModule().getModuleNameAttr()));

    // Return the hierchical path.
    auto instAttr = ArrayAttr::get(circuit.getContext(), insts);

    result = hierPathCache.getRefFor(instAttr);

    return success();
  }

  LogicalResult resolve(OwningModuleCache &cache, UnresolvedPathOp unresolved) {
    auto loc = unresolved.getLoc();
    ImplicitLocOpBuilder b(loc, unresolved);
    auto *context = b.getContext();

    /// Spelling takes the form
    /// "OMReferenceTarget:~Circuit|Foo/bar:Bar>member".
    auto target = unresolved.getTarget();
    auto kind = parsePathTargetKind(loc, target);
    if (failed(kind))
      return failure();

    // OMDeleted nodes do not have a target, so it is impossible to resolve
    // them to a real path.  We create a special constant for these path
    // values.
    if (!*kind) {
      // Deleted targets are turned into OMReference targets with a dangling
      // id
      // - i.e. the id is not attached to any target.
      auto targetKind = TargetKindAttr::get(context, TargetKind::Reference);
      auto id = DistinctAttr::create(UnitAttr::get(context));
      auto resolved = PathOp::create(b, targetKind, id);
      unresolved->replaceAllUsesWith(resolved);
      unresolved.erase();
      return success();
    }

    auto token = tokenizePath(target);
    if (!token)
      return emitError(loc)
             << "cannot tokenize annotation path \"" << target << "\"";

    // Resolve the target to a target.
    auto path = resolveEntities(*token, circuit, symbolTable, targetCache);
    if (!path)
      return failure();

    if (failed(verifyPathTargetType(
            *path, [&](StringRef message, Type type) -> LogicalResult {
              return emitError(loc, "unable to ") << message << type;
            })))
      return failure();

    auto owningModule = cache.lookup(unresolved);
    StringRef moduleName = "nullptr";
    if (owningModule)
      moduleName = owningModule.getModuleName();
    if (!owningModule)
      return unresolved->emitError("path does not have a single owning module");

    // Resolve a path to the operation in question.
    FlatSymbolRefAttr hierPathName;
    if (failed(resolveHierPath(loc, owningModule, *path, hierPathName)))
      return failure();

    track(unresolved, TargetKindAttr::get(context, **kind), path->ref,
          path->fieldIdx, hierPathName);
    return success();
  }

  LogicalResult resolve(LocalPathOp path) {
    auto module = path->getParentOfType<FModuleOp>();
    auto target = innerSymTables.getInnerSymbolTable(module).lookup(
        path.getTargetAttr().getAttr());
    if (!target)
      return path.emitOpError()
             << "cannot resolve inner symbol " << path.getTargetAttr();

    AnnoTarget annoTarget = OpAnnoTarget(target.getOp());
    if (target.isPort())
      annoTarget = PortAnnoTarget(module, target.getPort());
    track(path, path.getTargetKindAttr(), annoTarget, target.getField());
    return success();
  }

  void track(Operation *path, TargetKindAttr kind, AnnoTarget target,
             uint64_t fieldID, FlatSymbolRefAttr hierPathName = {}) {
    ImplicitLocOpBuilder b(path->getLoc(), path);
    auto id = DistinctAttr::create(b.getUnitAttr());
    NamedAttrList fields;
    fields.append("id", id);
    fields.append("class", b.getStringAttr("circt.tracker"));
    if (hierPathName)
      fields.append("circt.nonlocal", hierPathName);
    if (fieldID)
      fields.append("circt.fieldID", b.getI64IntegerAttr(fieldID));

    auto annotations = target.getAnnotations();
    annotations.addAnnotations({fields.getDictionary(b.getContext())});
    if (kind.getValue() == TargetKind::DontTouch)
      annotations.addDontTouch();
    target.setAnnotations(annotations);

    path->replaceAllUsesWith(PathOp::create(b, kind, id));
    path->erase();
  }

  CircuitOp circuit;
  SymbolTable symbolTable;
  hw::InnerSymbolTableCollection innerSymTables;
  CircuitTargetCache targetCache;
  InstanceGraph &instanceGraph;
  InstancePathCache instancePathCache;
  hw::InnerSymbolNamespaceCollection namespaces;
  HierPathCache hierPathCache;
  OpBuilder builder;
};
} // end anonymous namespace

//===----------------------------------------------------------------------===//
// Pass Infrastructure
//===----------------------------------------------------------------------===//

namespace {
struct ResolvePathsPass
    : public circt::firrtl::impl::ResolvePathsBase<ResolvePathsPass> {
  void runOnOperation() override;
};
} // end anonymous namespace

void ResolvePathsPass::runOnOperation() {
  auto circuit = getOperation();
  auto &instanceGraph = getAnalysis<InstanceGraph>();
  PathResolver resolver(circuit, instanceGraph);
  OwningModuleCache cache(instanceGraph);
  auto result = circuit.walk([&](Operation *op) {
    if (auto path = dyn_cast<LocalPathOp>(op))
      return WalkResult(resolver.resolve(path));
    if (auto path = dyn_cast<UnresolvedPathOp>(op))
      return WalkResult(resolver.resolve(cache, path));
    return WalkResult::advance();
  });
  if (result.wasInterrupted())
    signalPassFailure();
  markAnalysesPreserved<InstanceGraph>();
}
