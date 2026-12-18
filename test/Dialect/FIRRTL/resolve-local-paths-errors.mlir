// RUN: circt-opt %s --firrtl-resolve-local-paths -split-input-file -verify-diagnostics

firrtl.circuit "Top" {
  firrtl.module @Top() {
    firrtl.instance a @Mid()
    firrtl.instance b @Mid()
    // expected-error @below {{target is ambiguous beneath the containing module}}
    %p = firrtl.unresolved_path "OMReferenceTarget:~Top|Mid/leaf:Leaf>wire"
  }
  firrtl.module private @Mid() {
    firrtl.instance leaf @Leaf()
  }
  firrtl.module private @Leaf() {
    %wire = firrtl.wire : !firrtl.uint<1>
  }
}

// -----

firrtl.circuit "Top" {
  firrtl.module @Top() {
    firrtl.instance a @Producer()
    firrtl.instance b @Consumer()
  }
  firrtl.module private @Consumer() {
    // expected-error @below {{target is not beneath the containing module}}
    %p = firrtl.unresolved_path "OMReferenceTarget:~Top|Producer>wire"
  }
  firrtl.module private @Producer() {
    %wire = firrtl.wire : !firrtl.uint<1>
  }
}

// -----

firrtl.circuit "Top" {
  firrtl.module @Top() {
    // expected-error @below {{Instance target was deleted}}
    %p = firrtl.path instance distinct[0]<>
  }
}

// -----

firrtl.circuit "Top" {
  firrtl.module @Top() {
    // expected-error @below {{DontTouch target was deleted}}
    %p = firrtl.path dont_touch distinct[0]<>
  }
}

// -----

firrtl.circuit "Top" {
  firrtl.module @Top() {
    // expected-error @below {{OMDeleted references can not have targets}}
    %p = firrtl.unresolved_path "OMDeleted:~Top|Top>wire"
    %wire = firrtl.wire : !firrtl.uint<1>
  }
}

// -----

firrtl.circuit "Top" {
  firrtl.module @Top() {
    // expected-error @below {{expected ':' in target string}}
    %p = firrtl.unresolved_path "OMReferenceTarget"
  }
}

// -----

firrtl.circuit "Top" {
  firrtl.module @Top() {
    // expected-error @below {{unknown or missing OM reference type in target string: "OMUnknownTarget:~Top|Top>wire"}}
    %p = firrtl.unresolved_path "OMUnknownTarget:~Top|Top>wire"
    %wire = firrtl.wire : !firrtl.uint<1>
  }
}

// -----

firrtl.circuit "Top" {
  hw.hierpath private @left [@Top::@left, @Leaf]
  hw.hierpath private @right [@Top::@right, @Leaf]
  firrtl.module @Top() {
    firrtl.instance left sym @left @Leaf()
    firrtl.instance right sym @right @Leaf()
    // expected-error @below {{path identifier already found, paths must resolve to a unique target}}
    %p = firrtl.path reference distinct[0]<>
  }
  firrtl.module private @Leaf() {
    %wire = firrtl.wire {annotations = [{circt.nonlocal = @left, class = "circt.tracker", id = distinct[0]<>}, {circt.nonlocal = @right, class = "circt.tracker", id = distinct[0]<>}]} : !firrtl.uint<1>
  }
}

// -----

// expected-error @below {{cannot find name 'missing' in Top}}
firrtl.circuit "Top" {
  firrtl.module @Top() {
    %p = firrtl.unresolved_path "OMReferenceTarget:~Top|Top>missing"
  }
}
