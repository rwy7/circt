// RUN: circt-opt %s | FileCheck %s

firrtl.circuit "Empty" {
  firrtl.module @Empty(out %path: !firrtl.path) {
    // CHECK: %[[EMPTY:[^ ]+]] = firrtl.path_empty
    // CHECK-NEXT: firrtl.propassign %path, %[[EMPTY]] : !firrtl.path
    %empty = firrtl.path_empty
    firrtl.propassign %path, %empty : !firrtl.path
  }
}
