// RUN: circt-opt %s --firrtl-resolve-local-paths | FileCheck %s --check-prefix=BORE --implicit-check-not=firrtl.unresolved_path
// RUN: circt-opt %s --firrtl-resolve-paths --firrtl-resolve-local-paths | FileCheck %s --check-prefix=BORE --implicit-check-not='= firrtl.path{{ }}' --implicit-check-not=circt.tracker
// RUN: firtool %s --format=mlir --parse-only | FileCheck %s --check-prefix=DEFAULT
// RUN: firtool %s --format=mlir --parse-only --resolve-local-paths | FileCheck %s --check-prefix=OPTIN
// RUN: firtool %s --format=mlir --ir-hw --resolve-local-paths | FileCheck %s --check-prefix=HW

firrtl.circuit "Top" {
  // BORE-LABEL: firrtl.module @Top(
  // BORE-NEXT: %mid_path, %[[A:[^,]+]], %[[B:[^,]+]], %[[C:[^ ]+]] = firrtl.instance mid{{( sym @[^ ]+)?}} @Mid(in path: !firrtl.uint<1>, out path_0: !firrtl.path, out path_1: !firrtl.path, out path_2: !firrtl.path)
  // BORE-NEXT: firrtl.propassign %a, %[[A]] : !firrtl.path
  // BORE-NEXT: firrtl.propassign %b, %[[B]] : !firrtl.path
  // BORE-NEXT: firrtl.propassign %c, %[[C]] : !firrtl.path
  // BORE-NEXT: firrtl.matchingconnect %mid_path, %in
  // DEFAULT-LABEL: firrtl.module @Top(
  // DEFAULT: firrtl.propassign %a, %{{[0-9]+}} : !firrtl.path
  // DEFAULT: firrtl.instance mid {{.*}}@Mid(in path: !firrtl.uint<1>)
  // OPTIN-LABEL: firrtl.module @Top(
  // OPTIN: firrtl.instance mid @Mid(in path: !firrtl.uint<1>, out path_0: !firrtl.path, out path_1: !firrtl.path, out path_2: !firrtl.path)
  // OPTIN: firrtl.propassign %a, %mid_path_0 : !firrtl.path
  // HW-DAG: hw.hierpath private [[INSTANCE:@[^ ]+]] [@Mid::@{{[^]]+}}]
  // HW-DAG: hw.hierpath private [[PORT_PATH:@[^ ]+]] [@Leaf::@sym]
  // HW-DAG: hw.hierpath private [[FIELD_PATH:@[^ ]+]] [@Leaf::@sym_0]
  // HW-LABEL: om.class @Top_Class(
  // HW-SAME: -> (a: !om.path, b: !om.path, c: !om.path)
  // HW: om.object @Mid_Class
  // HW-LABEL: om.class private @Mid_Class(
  // HW: om.object @Leaf_Class
  // HW: om.path_create instance %basepath [[INSTANCE]]
  // HW-LABEL: om.class private @Leaf_Class(
  // HW-DAG: om.path_create member_reference %basepath [[PORT_PATH]]
  // HW-DAG: om.path_create reference %basepath [[FIELD_PATH]]
  firrtl.module @Top(in %in: !firrtl.uint<1>, out %a: !firrtl.path, out %b: !firrtl.path, out %c: !firrtl.path) {
    %aPath = firrtl.unresolved_path "OMReferenceTarget:~Top|Top/mid:Mid/leaf:Leaf>w.a"
    firrtl.propassign %a, %aPath : !firrtl.path
    %bPath = firrtl.unresolved_path "OMMemberReferenceTarget:~Top|Leaf>in"
    firrtl.propassign %b, %bPath : !firrtl.path
    %cPath = firrtl.unresolved_path "OMInstanceTarget:~Top|Top/mid:Mid/leaf:Leaf"
    firrtl.propassign %c, %cPath : !firrtl.path
    %mid = firrtl.instance mid @Mid(in path: !firrtl.uint<1>)
    firrtl.matchingconnect %mid, %in : !firrtl.uint<1>
  }

  // BORE-LABEL: firrtl.module private @Mid(
  // BORE-SAME: out %path_0: !firrtl.path, out %path_1: !firrtl.path, out %path_2: !firrtl.path)
  // BORE: %leaf_in, %[[LEAF_A:[^,]+]], %[[LEAF_B:[^ ]+]] = firrtl.instance leaf sym @[[LEAF:[^ ]+]] @Leaf(
  // BORE-DAG: firrtl.propassign %path_0, %[[LEAF_A]] : !firrtl.path
  // BORE-DAG: firrtl.propassign %path_1, %[[LEAF_B]] : !firrtl.path
  // BORE-DAG: %[[LOCAL_C:[^ ]+]] = firrtl.local_path instance @[[LEAF]]
  // BORE-DAG: firrtl.propassign %path_2, %[[LOCAL_C]] : !firrtl.path
  firrtl.module private @Mid(in %path: !firrtl.uint<1>) {
    %leaf = firrtl.instance leaf @Leaf(in in: !firrtl.uint<1>)
    firrtl.matchingconnect %leaf, %path : !firrtl.uint<1>
  }

  // BORE-LABEL: firrtl.module private @Leaf(
  // BORE-SAME: in %in: !firrtl.uint<1> sym @[[PORT:[^,]+]], out %path: !firrtl.path, out %path_0: !firrtl.path)
  // BORE-NEXT: %[[LOCAL_B:[^ ]+]] = firrtl.local_path member_reference @[[PORT]]
  // BORE-NEXT: firrtl.propassign %path_0, %[[LOCAL_B]] : !firrtl.path
  // BORE-NEXT: %w = firrtl.wire sym [<@[[FIELD:[^,]+]],1,public>]
  // BORE-NEXT: %[[LOCAL_A:[^ ]+]] = firrtl.local_path @[[FIELD]]
  // BORE-NEXT: firrtl.propassign %path, %[[LOCAL_A]] : !firrtl.path
  // OPTIN-LABEL: firrtl.module private @Leaf(
  // OPTIN: firrtl.path member_reference
  // OPTIN: firrtl.propassign %path_0
  firrtl.module private @Leaf(in %in: !firrtl.uint<1>) {
    %w = firrtl.wire : !firrtl.bundle<a: uint<1>>
    %a = firrtl.subfield %w[a] : !firrtl.bundle<a: uint<1>>
    firrtl.matchingconnect %a, %in : !firrtl.uint<1>
  }

  // This use is outside Top's hierarchy. It must be updated, but does not
  // make the implicit route from Top to Leaf ambiguous.
  // BORE-LABEL: firrtl.module @Other(
  // BORE: %other_in, %other_path, %other_path_0 = firrtl.instance other @Leaf(in in: !firrtl.uint<1>, out path: !firrtl.path, out path_0: !firrtl.path)
  // BORE-NEXT: firrtl.matchingconnect %other_in, %in
  firrtl.module @Other(in %in: !firrtl.uint<1>) {
    %other = firrtl.instance other @Leaf(in in: !firrtl.uint<1>)
    firrtl.matchingconnect %other, %in : !firrtl.uint<1>
  }
}
