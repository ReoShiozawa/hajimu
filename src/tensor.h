#ifndef HAJIMU_TENSOR_H
#define HAJIMU_TENSOR_H
#include "value.h"

Value builtin_tensor(int argc,Value *args);
Value builtin_reshape(int argc,Value *args);
Value builtin_tensor_get(int argc,Value *args);
Value builtin_tensor_add(int argc,Value *args);
Value builtin_tensor_mul(int argc,Value *args);
Value builtin_tensor_sum(int argc,Value *args);
Value builtin_tensor_transpose(int argc,Value *args);
Value builtin_tensor_matmul(int argc,Value *args);
Value tensor_as_array(const Tensor *t);
#endif
