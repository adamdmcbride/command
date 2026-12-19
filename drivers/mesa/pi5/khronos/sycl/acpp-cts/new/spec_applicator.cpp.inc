// Command OS harness patch: SYCL 2020 specialization constants. Each __acpp_spec_const_load(key, dst, size)
// call becomes a memcpy of the value bytes from a private constant (or is dropped: dst already holds the
// default), so later optimization folds the value into the kernel.
namespace {
llvm::Value *acppSpecResolveKeySource(llvm::Value *V) {
  V = V->stripPointerCasts();
  if (auto *CI = llvm::dyn_cast<llvm::CallInst>(V)) {
    llvm::Function *Callee = CI->getCalledFunction();
    if (Callee && !Callee->isDeclaration()) {
      for (auto &BB : *Callee)
        if (auto *R = llvm::dyn_cast<llvm::ReturnInst>(BB.getTerminator()))
          if (R->getReturnValue() && llvm::isa<llvm::Constant>(R->getReturnValue()))
            return R->getReturnValue();
    }
  }
  return V;
}
}

void LLVMToBackendTranslator::specializeSpecConstants(
    const std::vector<std::pair<std::string, std::vector<unsigned char>>> &Values) {
  SpecializationApplicators["__acpp_spec_constants"] = [this, Values](llvm::Module &M) {
    llvm::Function *Load = M.getFunction("__acpp_spec_const_load");
    if (!Load)
      return;
    llvm::SmallVector<llvm::CallInst *, 16> Calls;
    for (llvm::User *U : Load->users())
      if (auto *CI = llvm::dyn_cast<llvm::CallInst>(U))
        if (CI->getCalledFunction() == Load)
          Calls.push_back(CI);
    for (llvm::CallInst *CI : Calls) {
      llvm::StringRef Key;
      if (!llvm::getConstantStringInfo(acppSpecResolveKeySource(CI->getArgOperand(0)), Key)) {
        registerError("LLVMToBackend: specialization constant key is not a constant string");
        return;
      }
      const std::vector<unsigned char> *Bytes = nullptr;
      for (const auto &E : Values)
        if (E.first == Key.str())
          Bytes = &E.second;
      if (Bytes) {
        auto *Size = llvm::dyn_cast<llvm::ConstantInt>(CI->getArgOperand(2));
        if (!Size || Size->getZExtValue() != Bytes->size()) {
          registerError("LLVMToBackend: specialization constant size mismatch for " + Key.str());
          return;
        }
        llvm::Constant *Data = llvm::ConstantDataArray::get(
            M.getContext(), llvm::ArrayRef<uint8_t>(Bytes->data(), Bytes->size()));
        auto *G = new llvm::GlobalVariable(M, Data->getType(), true, llvm::GlobalValue::PrivateLinkage,
                                           Data, "__acpp_spec_const_value");
        llvm::IRBuilder<> B(CI);
        B.CreateMemCpy(CI->getArgOperand(1), llvm::MaybeAlign(1), G, llvm::MaybeAlign(1),
                       Bytes->size());
      }
      CI->eraseFromParent();
    }
    if (Load->use_empty())
      Load->eraseFromParent();
  };
}
