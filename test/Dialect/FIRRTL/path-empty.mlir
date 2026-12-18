// RUN: circt-opt %s | FileCheck %s
// RUN: circt-opt %s -firrtl-lower-classes | FileCheck %s --check-prefix=OM

firrtl.circuit "Empty" {
  // OM-LABEL: om.class @Empty_Class(
  // OM: %[[EMPTY:[^ ]+]] = om.path_empty
  // OM-NEXT: om.class.fields %[[EMPTY]] : !om.path
  firrtl.module @Empty(out %path: !firrtl.path) {
    // CHECK: %[[EMPTY:[^ ]+]] = firrtl.path_empty
    // CHECK-NEXT: firrtl.propassign %path, %[[EMPTY]] : !firrtl.path
    %empty = firrtl.path_empty
    firrtl.propassign %path, %empty : !firrtl.path
  }
}
