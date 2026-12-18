//===- PathResolution.h - FIRRTL path resolution utilities ------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef CIRCT_LIB_DIALECT_FIRRTL_TRANSFORMS_PATHRESOLUTION_H
#define CIRCT_LIB_DIALECT_FIRRTL_TRANSFORMS_PATHRESOLUTION_H

#include "circt/Dialect/FIRRTL/FIRRTLAnnotationHelper.h"

namespace circt::firrtl {

/// Strip the target kind from the spelling. An absent kind denotes OMDeleted.
inline FailureOr<std::optional<TargetKind>>
parsePathTargetKind(Location loc, StringRef &text) {
  if (text.consume_front("OMDeleted:")) {
    if (!text.empty()) {
      emitError(loc, "OMDeleted references can not have targets");
      return failure();
    }
    return std::optional<TargetKind>();
  }

  TargetKind kind;
  if (text.consume_front("OMDontTouchedReferenceTarget"))
    kind = TargetKind::DontTouch;
  else if (text.consume_front("OMInstanceTarget"))
    kind = TargetKind::Instance;
  else if (text.consume_front("OMMemberInstanceTarget"))
    kind = TargetKind::MemberInstance;
  else if (text.consume_front("OMMemberReferenceTarget"))
    kind = TargetKind::MemberReference;
  else if (text.consume_front("OMReferenceTarget"))
    kind = TargetKind::Reference;
  else {
    emitError(loc)
        << "unknown or missing OM reference type in target string: \"" << text
        << "\"";
    return failure();
  }
  if (!text.consume_front(":")) {
    emitError(loc, "expected ':' in target string");
    return failure();
  }
  return std::optional(kind);
}

inline LogicalResult verifyDeletedPath(PathOp path) {
  if (path.getTargetKind() == TargetKind::DontTouch)
    return emitError(path.getLoc(), "DontTouch target was deleted");
  if (path.getTargetKind() == TargetKind::Instance)
    return emitError(path.getLoc(), "Instance target was deleted");
  return success();
}

/// Require a hardware leaf so lowering cannot split a path target into several
/// declarations. Targets such as modules and instances may have no type.
inline LogicalResult
verifyPathTargetType(const AnnoPathValue &target,
                     function_ref<LogicalResult(StringRef, Type)> emitError) {
  auto type = target.ref.getType();
  if (!type)
    return success();
  auto base = type_dyn_cast<FIRRTLBaseType>(type);
  if (!base)
    return emitError("target non-hardware type ", type);
  auto leaf = hw::FieldIdImpl::getFinalTypeByFieldID(base, target.fieldIdx);
  if (type_isa<BundleType, FVectorType>(leaf))
    return emitError("target aggregate type ", leaf);
  return success();
}

} // namespace circt::firrtl

#endif // CIRCT_LIB_DIALECT_FIRRTL_TRANSFORMS_PATHRESOLUTION_H
