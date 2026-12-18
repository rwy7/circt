// RUN: circt-opt %s --firrtl-resolve-local-paths | FileCheck %s --check-prefix=FIRRTL --implicit-check-not='= firrtl.path{{ }}' --implicit-check-not=firrtl.unresolved_path
// RUN: circt-opt %s --firrtl-resolve-paths --firrtl-resolve-local-paths | FileCheck %s --check-prefix=FIRRTL --implicit-check-not='= firrtl.path{{ }}'
// RUN: circt-opt %s --firrtl-resolve-local-paths --firrtl-lower-classes | FileCheck %s --check-prefix=OM --implicit-check-not=firrtl.path_empty

firrtl.circuit "Deleted" {
  // FIRRTL-LABEL: firrtl.module @Deleted(
  // FIRRTL: %[[REF:[^ ]+]] = firrtl.path_empty
  // FIRRTL-NEXT: %[[MEM_REF:[^ ]+]] = firrtl.path_empty
  // FIRRTL-NEXT: %[[MEM_INST:[^ ]+]] = firrtl.path_empty
  // FIRRTL-NEXT: %[[EXPLICIT:[^ ]+]] = firrtl.path_empty
  // FIRRTL-NEXT: firrtl.propassign %ref, %[[REF]] : !firrtl.path
  // FIRRTL-NEXT: firrtl.propassign %memRef, %[[MEM_REF]] : !firrtl.path
  // FIRRTL-NEXT: firrtl.propassign %memInst, %[[MEM_INST]] : !firrtl.path
  // FIRRTL-NEXT: firrtl.propassign %explicit, %[[EXPLICIT]] : !firrtl.path
  // OM-LABEL: om.class @Deleted_Class(
  // OM: %[[REF:[^ ]+]] = om.path_empty
  // OM-NEXT: %[[MEM_REF:[^ ]+]] = om.path_empty
  // OM-NEXT: %[[MEM_INST:[^ ]+]] = om.path_empty
  // OM-NEXT: %[[EXPLICIT:[^ ]+]] = om.path_empty
  // OM-NEXT: om.class.fields %[[REF]], %[[MEM_REF]], %[[MEM_INST]], %[[EXPLICIT]] : !om.path, !om.path, !om.path, !om.path
  firrtl.module @Deleted(out %ref: !firrtl.path, out %memRef: !firrtl.path, out %memInst: !firrtl.path, out %explicit: !firrtl.path) {
    %r = firrtl.path reference distinct[0]<>
    %mr = firrtl.path member_reference distinct[1]<>
    %mi = firrtl.path member_instance distinct[2]<>
    %e = firrtl.unresolved_path "OMDeleted:"
    firrtl.propassign %ref, %r : !firrtl.path
    firrtl.propassign %memRef, %mr : !firrtl.path
    firrtl.propassign %memInst, %mi : !firrtl.path
    firrtl.propassign %explicit, %e : !firrtl.path
  }
}
