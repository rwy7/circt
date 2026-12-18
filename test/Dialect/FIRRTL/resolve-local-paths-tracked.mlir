// RUN: circt-opt %s --firrtl-resolve-local-paths | FileCheck %s --implicit-check-not='= firrtl.path{{ }}' --implicit-check-not=circt.tracker
// RUN: circt-opt %s --firrtl-resolve-local-paths --firrtl-lower-classes | FileCheck %s --check-prefix=OM

firrtl.circuit "Top" {
  hw.hierpath private @fromTop [@Top::@owner, @Owner::@mid, @Mid::@selected, @Leaf]
  hw.hierpath private @fromMid [@Mid::@selected, @Leaf]
  hw.hierpath private @toMid [@Top::@owner, @Owner::@mid, @Mid]

  // CHECK-LABEL: firrtl.module @Top()
  // CHECK-NEXT: firrtl.instance owner sym @owner @Owner(out member: !firrtl.path, out inst: !firrtl.path)
  firrtl.module @Top() {
    %member, %inst = firrtl.instance owner sym @owner @Owner(out member: !firrtl.path, out inst: !firrtl.path)
  }

  // CHECK-LABEL: firrtl.module private @Owner(
  // CHECK: %[[MEMBER:[^,]+]], %[[INST:[^ ]+]] = firrtl.instance mid sym @mid @Mid(out path: !firrtl.path, out path_0: !firrtl.path)
  // CHECK-NEXT: firrtl.propassign %member, %[[MEMBER]] : !firrtl.path
  // CHECK-NEXT: firrtl.propassign %inst, %[[INST]] : !firrtl.path
  // CHECK-NEXT: %protected = firrtl.wire sym @[[PROTECTED:[^ ]+]] {annotations = [{class = "firrtl.transforms.DontTouchAnnotation"}]}
  // CHECK-NEXT: firrtl.local_path dont_touch @[[PROTECTED]]
  // OM-LABEL: om.class private @Owner_Class(
  // OM: om.path_create dont_touch %basepath
  firrtl.module private @Owner(out %member: !firrtl.path, out %inst: !firrtl.path) {
    firrtl.instance mid sym @mid @Mid()
    // Trimming @fromTop to Owner and inferring the Owner-to-Mid hop for
    // @fromMid must select the same occurrence of the wire.
    %m = firrtl.path member_instance distinct[0]<>
    firrtl.propassign %member, %m : !firrtl.path
    // Forwarding %m clones both the tracked instance and the @toMid hop.
    %i = firrtl.path instance distinct[1]<>
    firrtl.propassign %inst, %i : !firrtl.path
    %protected = firrtl.wire {annotations = [{class = "circt.tracker", id = distinct[2]<>}]} : !firrtl.uint<1>
    %d = firrtl.path dont_touch distinct[2]<>
  }

  // CHECK-LABEL: firrtl.module private @Mid(out %path: !firrtl.path, out %path_0: !firrtl.path)
  // OM-LABEL: om.class private @Mid_Class(
  // OM: om.path_create instance %basepath
  // CHECK: %[[SELECTED:[^ ]+]] = firrtl.instance selected sym @selected @Leaf(out path: !firrtl.path)
  // CHECK-NEXT: %[[LOCAL_INST:[^ ]+]] = firrtl.local_path instance @selected
  // CHECK-NEXT: firrtl.propassign %path_0, %[[LOCAL_INST]] : !firrtl.path
  // CHECK-NEXT: firrtl.propassign %path, %[[SELECTED]] : !firrtl.path
  // CHECK-NEXT: firrtl.instance other @Leaf(out path: !firrtl.path)
  firrtl.module private @Mid() {
    firrtl.instance selected sym @selected {annotations = [{circt.nonlocal = @toMid, class = "circt.tracker", id = distinct[1]<>}]} @Leaf()
    firrtl.instance other @Leaf()
  }

  // CHECK-LABEL: firrtl.module private @Leaf(out %path: !firrtl.path)
  // OM-LABEL: om.class private @Leaf_Class(
  // OM: om.path_create member_reference %basepath
  // CHECK: %[[LOCAL_MEMBER:[^ ]+]] = firrtl.local_path member_instance @signal
  // CHECK-NEXT: firrtl.propassign %path, %[[LOCAL_MEMBER]] : !firrtl.path
  firrtl.module private @Leaf() {
    %w = firrtl.wire sym @signal {annotations = [{circt.nonlocal = @fromTop, class = "circt.tracker", id = distinct[0]<>}, {circt.nonlocal = @fromMid, class = "circt.tracker", id = distinct[0]<>}]} : !firrtl.uint<1>
  }
}
