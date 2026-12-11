//===- HWModuleTest.cpp - HW Module utility tests -------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "circt/Dialect/HW/HWDialect.h"
#include "circt/Dialect/HW/HWInstanceGraph.h"
#include "circt/Dialect/HW/HWOps.h"
#include "circt/Dialect/HW/InnerSymbolTable.h"
#include "mlir/IR/AttrTypeSubElements.h"
#include "mlir/IR/ImplicitLocOpBuilder.h"
#include "llvm/ADT/PostOrderIterator.h"
#include "gtest/gtest.h"

using namespace mlir;
using namespace circt;
using namespace hw;

namespace {

TEST(HWModuleOpTest, AddOutputs) {
  // Create a hw.module with no ports.
  MLIRContext context;
  context.loadDialect<HWDialect>();
  LocationAttr loc = UnknownLoc::get(&context);
  auto module = ModuleOp::create(loc);
  auto builder = ImplicitLocOpBuilder::atBlockEnd(loc, module.getBody());
  auto top = HWModuleOp::create(builder, StringAttr::get(&context, "Top"),
                                ArrayRef<PortInfo>{});

  builder.setInsertionPointToStart(top.getBodyBlock());
  auto wireTy = builder.getIntegerType(2);

  // Add two ports.
  SmallVector<std::pair<StringAttr, Value>> appendPorts;
  auto wireA = ConstantOp::create(builder, wireTy, 0);
  appendPorts.emplace_back(builder.getStringAttr("a"), wireA);
  auto wireD = ConstantOp::create(builder, wireTy, 1);
  appendPorts.emplace_back(builder.getStringAttr("d"), wireD);
  top.appendOutputs(appendPorts);

  SmallVector<std::pair<StringAttr, Value>> insertPorts;
  auto wireB = ConstantOp::create(builder, wireTy, 2);
  insertPorts.emplace_back(builder.getStringAttr("b"), wireB);
  auto wireC = ConstantOp::create(builder, wireTy, 3);
  insertPorts.emplace_back(builder.getStringAttr("c"), wireC);
  top.insertOutputs(1, insertPorts);

  // Convenience methods.
  auto wireF = hw::ConstantOp::create(builder, APInt(2, 0));
  top.appendOutput("f", wireF);
  auto wireQ = hw::ConstantOp::create(builder, APInt(2, 0));
  top.prependOutput("q", wireQ);

  auto ports = top.getPortList();
  ASSERT_EQ(ports.size(), 6u);

  EXPECT_EQ(ports[0].name, builder.getStringAttr("q"));
  EXPECT_EQ(ports[0].dir, ModulePort::Direction::Output);
  EXPECT_EQ(ports[0].type, wireTy);

  EXPECT_EQ(ports[1].name, builder.getStringAttr("a"));
  EXPECT_EQ(ports[1].dir, ModulePort::Direction::Output);
  EXPECT_EQ(ports[1].type, wireTy);

  EXPECT_EQ(ports[2].name, builder.getStringAttr("b"));
  EXPECT_EQ(ports[2].dir, ModulePort::Direction::Output);
  EXPECT_EQ(ports[2].type, wireTy);

  EXPECT_EQ(ports[3].name, builder.getStringAttr("c"));
  EXPECT_EQ(ports[3].dir, ModulePort::Direction::Output);
  EXPECT_EQ(ports[3].type, wireTy);

  EXPECT_EQ(ports[4].name, builder.getStringAttr("d"));
  EXPECT_EQ(ports[4].dir, ModulePort::Direction::Output);
  EXPECT_EQ(ports[4].type, wireTy);

  EXPECT_EQ(ports[5].name, builder.getStringAttr("f"));
  EXPECT_EQ(ports[5].dir, ModulePort::Direction::Output);
  EXPECT_EQ(ports[5].type, wireTy);

  auto output = cast<OutputOp>(top.getBodyBlock()->getTerminator());
  ASSERT_EQ(output->getNumOperands(), 6u);

  EXPECT_EQ(output->getOperand(0), wireQ.getResult());
  EXPECT_EQ(output->getOperand(1), wireA.getResult());
  EXPECT_EQ(output->getOperand(2), wireB.getResult());
  EXPECT_EQ(output->getOperand(3), wireC.getResult());
  EXPECT_EQ(output->getOperand(4), wireD.getResult());
  EXPECT_EQ(output->getOperand(5), wireF.getResult());
}

TEST(HWModuleOpTest, AddInputs) {
  // Create a hw.module with no ports.
  MLIRContext context;
  context.loadDialect<HWDialect>();
  LocationAttr loc = UnknownLoc::get(&context);
  auto module = ModuleOp::create(loc);
  auto builder = ImplicitLocOpBuilder::atBlockEnd(loc, module.getBody());
  auto top = HWModuleOp::create(builder, StringAttr::get(&context, "Top"),
                                ArrayRef<PortInfo>{});

  builder.setInsertionPointToStart(top.getBodyBlock());

  // Convenience methods.
  auto tyF = builder.getIntegerType(6);
  top.appendInput("f", tyF);
  auto tyQ = builder.getIntegerType(1);
  top.prependInput("q", tyQ);

  auto ports = top.getPortList();
  ASSERT_EQ(ports.size(), 2u);

  EXPECT_EQ(ports[0].name, builder.getStringAttr("q"));
  EXPECT_EQ(ports[0].dir, ModulePort::Direction::Input);
  EXPECT_EQ(ports[0].type, tyQ);

  EXPECT_EQ(ports[1].name, builder.getStringAttr("f"));
  EXPECT_EQ(ports[1].dir, ModulePort::Direction::Input);
  EXPECT_EQ(ports[1].type, tyF);
}

TEST(InnerSymbolTableTest, Mutations) {
  MLIRContext context;
  context.loadDialect<HWDialect>();
  LocationAttr loc = UnknownLoc::get(&context);
  OwningOpRef<ModuleOp> module = ModuleOp::create(loc);
  auto builder = ImplicitLocOpBuilder::atBlockEnd(loc, module->getBody());
  auto top = HWModuleOp::create(builder, builder.getStringAttr("Top"),
                                ArrayRef<PortInfo>{});
  auto input =
      top.prependInput("in", ArrayType::get(builder.getI1Type(), 2)).second;
  builder.setInsertionPointToStart(top.getBodyBlock());
  auto name = builder.getStringAttr("sym");
  auto wire = WireOp::create(builder, input, "wire", InnerSymAttr::get(name));

  InnerSymbolTable table(top);
  InnerSymTarget wireTarget(wire);
  InnerSymTarget portTarget(0, top);
  auto fieldTarget = InnerSymTarget::getTargetForSubfield(portTarget, 1);
  EXPECT_TRUE(table.lookup(name) == wireTarget);
  EXPECT_EQ(table.insert(name, wireTarget), name);

  auto occupied = builder.getStringAttr("sym_0");
  EXPECT_EQ(table.insert(occupied, portTarget), occupied);
  auto unique = table.insert(name, fieldTarget);
  EXPECT_EQ(unique, builder.getStringAttr("sym_1"));
  EXPECT_TRUE(table.lookup(unique) == fieldTarget);
  EXPECT_TRUE(table.lookup(occupied) == portTarget);
  EXPECT_EQ(table.lookupOp(name), wire.getOperation());

  // Retarget without consulting the symbol attributes in the IR.
  EXPECT_FALSE(InnerSymbolTable::getInnerSymbol(fieldTarget));
  table.update(name, fieldTarget);
  EXPECT_TRUE(table.lookup(name) == fieldTarget);
  EXPECT_EQ(table.lookupOp(name), nullptr);
  EXPECT_EQ(wire.getInnerSymAttr().getSymName(), name);
  EXPECT_FALSE(InnerSymbolTable::getInnerSymbol(fieldTarget));

  table.remove(name);
  EXPECT_FALSE(table.lookup(name));
  EXPECT_TRUE(table.lookup(unique) == fieldTarget);
  EXPECT_EQ(table.insert(name, wireTarget), name);
}

TEST(InnerSymbolTableTest, InsertOp) {
  MLIRContext context;
  context.loadDialect<HWDialect>();
  LocationAttr loc = UnknownLoc::get(&context);
  OwningOpRef<ModuleOp> module = ModuleOp::create(loc);
  auto builder = ImplicitLocOpBuilder::atBlockEnd(loc, module->getBody());
  PortInfo port;
  port.name = builder.getStringAttr("in");
  port.type = ArrayType::get(builder.getI1Type(), 2);
  port.dir = ModulePort::Direction::Input;
  auto portName = builder.getStringAttr("port");
  port.setSym(InnerSymAttr::get(portName), &context);
  auto top = HWModuleOp::create(builder, builder.getStringAttr("Top"),
                                ArrayRef<PortInfo>(port));
  auto input = top.getBodyBlock()->getArgument(0);
  builder.setInsertionPointToStart(top.getBodyBlock());
  auto wireName = builder.getStringAttr("wire");
  auto wire =
      WireOp::create(builder, input, "wire", InnerSymAttr::get(wireName));
  InnerSymbolTable table(top);

  auto privateVisibility = builder.getStringAttr("private");
  auto retained = InnerSymPropertiesAttr::get(
      &context, builder.getStringAttr("port_0"), 1, privateVisibility);
  auto attr = InnerSymAttr::get(
      &context,
      {InnerSymPropertiesAttr::get(portName), retained,
       InnerSymPropertiesAttr::get(&context, wireName, 2, privateVisibility)});
  auto inserted = WireOp::create(builder, input, "inserted", attr);
  auto result = table.insert(inserted);
  auto uniquePortName = builder.getStringAttr("port_1");
  auto uniqueWireName = builder.getStringAttr("wire_2");
  auto expected = InnerSymAttr::get(
      &context, {InnerSymPropertiesAttr::get(uniquePortName), retained,
                 InnerSymPropertiesAttr::get(&context, uniqueWireName, 2,
                                             privateVisibility)});
  EXPECT_EQ(result.size(), 3u);
  EXPECT_EQ(result.lookup(portName), uniquePortName);
  EXPECT_EQ(result.lookup(wireName), uniqueWireName);
  EXPECT_EQ(result.lookup(retained.getName()), retained.getName());
  EXPECT_EQ(inserted.getInnerSymAttr(), expected);
  auto reinserted = table.insert(inserted);
  EXPECT_EQ(reinserted.size(), expected.size());
  for (auto prop : expected)
    EXPECT_EQ(reinserted.lookup(prop.getName()), prop.getName());

  auto oldParent = builder.getStringAttr("Old");
  auto newParent = top.getModuleNameAttr();
  auto foreign = InnerRefAttr::get(newParent, portName);
  auto payload = [&](ArrayRef<Attribute> refs) {
    return builder.getDictionaryAttr(
        {builder.getNamedAttr("refs", builder.getArrayAttr(refs))});
  };
  wire->setAttr(
      "test.refs",
      payload({InnerRefAttr::get(oldParent, portName),
               InnerRefAttr::get(oldParent, retained.getName()), foreign}));
  AttrTypeReplacer replacer;
  replacer.addReplacement([&](InnerRefAttr ref) {
    if (ref.getModule() == oldParent)
      if (auto name = result.lookup(ref.getName()))
        ref = InnerRefAttr::get(newParent, name);
    return std::pair{ref, WalkResult::skip()};
  });
  replacer.replaceElementsIn(wire);
  EXPECT_EQ(
      wire->getAttr("test.refs"),
      payload({InnerRefAttr::get(newParent, uniquePortName),
               InnerRefAttr::get(newParent, retained.getName()), foreign}));

  auto unnamed = WireOp::create(builder, input);
  EXPECT_TRUE(table.insert(unnamed).empty());

  InnerSymbolTable rebuilt(top);
  for (auto *symbols : {&table, &rebuilt}) {
    EXPECT_TRUE(symbols->lookup(portName) == InnerSymTarget(0, top));
    EXPECT_EQ(symbols->lookupOp(wireName), wire.getOperation());
    EXPECT_EQ(symbols->lookupOp(uniquePortName), inserted.getOperation());
    EXPECT_TRUE(symbols->lookup(retained.getName()) ==
                InnerSymTarget(inserted, 1));
    EXPECT_TRUE(symbols->lookup(uniqueWireName) == InnerSymTarget(inserted, 2));
  }
}

} // namespace
