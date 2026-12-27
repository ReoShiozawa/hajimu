#include "tensor.h"
#include "evaluator.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

// 1バッファ128 MiBまで。積を計算する前に検査し、32bit/WASMでも同じ範囲を使う。
#define ELEMENT_LIMIT (1 << 24)

static Value fail(const char *message) {
    builtin_runtime_error("%s",message);
    return value_null();
}

static bool integer(Value v,int low,int high) {
    return v.type==VALUE_NUMBER && v.number>=low && v.number<=high && trunc(v.number)==v.number;
}

static Value allocate(int rank,const int *shape) {
    int count=1;
    for (int i=0;i<rank;i++) {
        if (shape[i]<1 || shape[i]>ELEMENT_LIMIT/count)
            return fail("テンソルの各次元は正の整数、全体は16777216要素以下にしてください");
        count*=shape[i];
    }
    Tensor *t=calloc(1,sizeof(Tensor)+(size_t)count*sizeof(double));
    if (!t) return fail("テンソルを確保できません。要素数を減らしてください");
    t->rank=rank;
    t->count=count;
    memcpy(t->shape,shape,(size_t)rank*sizeof(int));
    Value result=value_null();
    result.type=VALUE_TENSOR;
    result.tensor=t;
    result.ref_count=1;
    return result;
}

static bool flatten(Value v,Tensor *t,int axis,int *offset) {
    if (axis==t->rank) {
        if (v.type!=VALUE_NUMBER) return false;
        t->data[(*offset)++]=v.number;
        return true;
    }
    if (v.type!=VALUE_ARRAY || v.array.length!=t->shape[axis]) return false;
    for (int i=0;i<v.array.length;i++)
        if (!flatten(v.array.elements[i],t,axis+1,offset)) return false;
    return true;
}

static Value convert(Value input) {
    if (input.type==VALUE_TENSOR) return value_copy(input);
    int dims[TENSOR_RANK_MAX],rank=0;
    if (input.type==VALUE_MATRIX) {
        dims[rank++]=input.matrix.rows;
        dims[rank++]=input.matrix.cols;
    } else if (input.type==VALUE_NUMERIC_ARRAY) dims[rank++]=input.numeric_array.length;
    else {
        Value first=input;
        while (first.type==VALUE_ARRAY) {
            if (rank==TENSOR_RANK_MAX || !first.array.length) return fail("テンソルは空でない1〜8次元の配列にしてください");
            dims[rank++]=first.array.length;
            first=first.array.elements[0];
        }
        if (!rank || first.type!=VALUE_NUMBER) return fail("tensor には数値の配列、数値ベクトル、行列を渡してください");
    }
    Value result=allocate(rank,dims);
    if (result.type!=VALUE_TENSOR) return result;
    Tensor *t=result.tensor;
    if (input.type==VALUE_ARRAY) {
        int offset=0;
        if (!flatten(input,t,0,&offset)) {
            value_free(&result);
            return fail("各軸の長さをそろえ、すべての要素を数値にしてください");
        }
    } else for (int i=0;i<t->count;i++) {
        t->data[i]=input.type==VALUE_MATRIX ? matrix_get(&input,i/dims[1],i%dims[1]) :
                   numeric_array_get(&input,i);
    }
    return result;
}

Value builtin_tensor(int argc,Value *args) {
    Value result=convert(args[0]);
    if (argc==1 || result.type!=VALUE_TENSOR) return result;
    Value dims=args[1];
    Tensor *t=result.tensor;
    int inferred=-1,known=1;
    if (dims.type!=VALUE_ARRAY || dims.array.length<1 || dims.array.length>TENSOR_RANK_MAX) goto invalid;
    t->rank=dims.array.length;
    for (int i=0;i<t->rank;i++) {
        Value d=dims.array.elements[i];
        if (integer(d,-1,-1) && inferred<0) inferred=i;
        else if (integer(d,1,t->count/known)) {
            t->shape[i]=(int)d.number;
            known*=t->shape[i];
        } else goto invalid;
    }
    if (inferred>=0 && t->count%known==0) t->shape[inferred]=t->count/known;
    else if (known!=t->count) goto invalid;
    return result;
invalid:
    value_free(&result);
    return fail("reshape の形状は積が要素数と等しい1〜8個の正整数です。-1で1軸だけ推定できます");
}

Value builtin_reshape(int argc,Value *args) {
    return builtin_tensor(argc,args);
}

Value builtin_tensor_get(int argc,Value *args) {
    (void)argc;
    if (args[0].type!=VALUE_TENSOR || args[1].type!=VALUE_ARRAY ||
        args[0].tensor->rank!=args[1].array.length)
        return fail("tensor_get にはテンソルと次元数と同じ長さの添字配列が必要です");
    const Tensor *t=args[0].tensor;
    int offset=0;
    for (int i=0;i<t->rank;i++) {
        Value index=args[1].array.elements[i];
        if (!integer(index,0,t->shape[i]-1)) {
            builtin_runtime_error("軸%dの添字は0〜%dの整数にしてください",i,t->shape[i]-1);
            return value_null();
        }
        offset=offset*t->shape[i]+(int)index.number;
    }
    return value_number(t->data[offset]);
}

static Value nested(const Tensor *t,int axis,int *offset) {
    if (axis==t->rank) return value_number(t->data[(*offset)++]);
    Value out=value_array_with_capacity(t->shape[axis]);
    if (out.type!=VALUE_ARRAY || !out.array.elements) return fail("配列のメモリを確保できません");
    for (int i=0;i<t->shape[axis];i++) {
        Value item=nested(t,axis+1,offset);
        if (item.type==VALUE_NULL) { value_free(&out); return item; }
        out.array.elements[out.array.length++]=item;
    }
    return out;
}

Value tensor_as_array(const Tensor *t) {
    int offset=0,level=1,total=0;
    for (int i=0;i<t->rank;i++) {
        level*=t->shape[i];
        total+=level;
    }
    if (total>1000000) return fail("to_array は入れ子を含め100万要素までです。先に集計してください");
    return nested(t,0,&offset);
}

// 末尾の軸をそろえ、長さ1または存在しない軸をストライド0で繰り返し参照する。
static bool broadcast(int na,const int *a,int nb,const int *b,int *dims,int *sa,int *sb) {
    int width_a=1,width_b=1;
    for (int i=(na>nb ? na : nb)-1;i>=0;i--) {
        int x=na>0 ? a[--na] : 1;
        int y=nb>0 ? b[--nb] : 1;
        if (x!=y && x!=1 && y!=1) return false;
        dims[i]=x>y ? x : y;
        sa[i]=x==1 ? 0 : width_a;
        sb[i]=y==1 ? 0 : width_b;
        width_a*=x;
        width_b*=y;
    }
    return true;
}

static int locate(int flat,int rank,const int *dims,const int *stride) {
    int offset=0;
    for (int i=rank-1;i>=0;i--) {
        offset+=(flat%dims[i])*stride[i];
        flat/=dims[i];
    }
    return offset;
}

static Value elementwise(Value *args,bool multiply) {
    const Tensor *a=args[0].type==VALUE_TENSOR ? args[0].tensor : NULL;
    const Tensor *b=args[1].type==VALUE_TENSOR ? args[1].tensor : NULL;
    if ((!a && !b) || (!a && args[0].type!=VALUE_NUMBER) || (!b && args[1].type!=VALUE_NUMBER))
        return fail("テンソル同士、またはテンソルと数値を指定してください");
    int dims[TENSOR_RANK_MAX],sa[TENSOR_RANK_MAX],sb[TENSOR_RANK_MAX];
    int na=a ? a->rank : 0, nb=b ? b->rank : 0, rank=na>nb ? na : nb;
    if (!broadcast(na,a?a->shape:NULL,nb,b?b->shape:NULL,dims,sa,sb))
        return fail("末尾から比較し、各軸の長さを一致させるか1にしてください");
    Value out=allocate(rank,dims);
    if (out.type!=VALUE_TENSOR) return out;
    for (int i=0;i<out.tensor->count;i++) {
        double x=a ? a->data[locate(i,rank,dims,sa)] : args[0].number;
        double y=b ? b->data[locate(i,rank,dims,sb)] : args[1].number;
        out.tensor->data[i]=multiply ? x*y : x+y;
    }
    return out;
}

Value builtin_tensor_add(int argc,Value *args) { (void)argc; return elementwise(args,false); }
Value builtin_tensor_mul(int argc,Value *args) { (void)argc; return elementwise(args,true); }

Value builtin_tensor_sum(int argc,Value *args) {
    if (args[0].type!=VALUE_TENSOR) return fail("tensor_sum の第1引数はテンソルです");
    const Tensor *t=args[0].tensor;
    int width=t->count,inner=1,rank=0,dims[TENSOR_RANK_MAX];
    if (argc==2) {
        if (!integer(args[1],-t->rank,t->rank-1)) return fail("tensor_sum の軸が範囲外です");
        int axis=((int)args[1].number+t->rank)%t->rank;
        width=t->shape[axis];
        for (int i=0;i<t->rank;i++) {
            if (i!=axis) dims[rank++]=t->shape[i];
            if (i>axis) inner*=t->shape[i];
        }
    }
    Value result=rank ? allocate(rank,dims) : value_null();
    if (rank && result.type!=VALUE_TENSOR) return result;
    for (int i=0;i<t->count/width;i++) {
        int offset=i/inner*width*inner+i%inner;
        double sum=0,correction=0;
        for (int j=0;j<width;j++) {
            double x=t->data[offset+j*inner],next=sum+x;
            if (isfinite(next)) correction+=fabs(sum)>=fabs(x) ? (sum-next)+x : (x-next)+sum;
            sum=next;
        }
        if (!rank) return value_number(sum+correction);
        result.tensor->data[i]=sum+correction;
    }
    return result;
}

Value builtin_tensor_transpose(int argc,Value *args) {
    if (args[0].type!=VALUE_TENSOR) return fail("tensor_transpose の第1引数はテンソルです");
    const Tensor *t=args[0].tensor;
    if (argc==2 && (args[1].type!=VALUE_ARRAY || args[1].array.length!=t->rank))
        return fail("転置する全軸の順番を指定してください");
    int dims[TENSOR_RANK_MAX],stride[TENSOR_RANK_MAX],original[TENSOR_RANK_MAX];
    int step=1,seen=0;
    for (int i=t->rank-1;i>=0;i--) { original[i]=step; step*=t->shape[i]; }
    for (int i=0;i<t->rank;i++) {
        Value axis=argc==2 ? args[1].array.elements[i] : value_number(t->rank-1-i);
        if (!integer(axis,0,t->rank-1) || (seen & (1<<(int)axis.number)))
            return fail("転置の軸は0から次元数-1まで重複なく指定してください");
        int k=(int)axis.number;
        seen|=1<<k;
        dims[i]=t->shape[k];
        stride[i]=original[k];
    }
    Value out=allocate(t->rank,dims);
    if (out.type!=VALUE_TENSOR) return out;
    for (int i=0;i<t->count;i++) out.tensor->data[i]=t->data[locate(i,t->rank,dims,stride)];
    return out;
}

Value builtin_tensor_matmul(int argc,Value *args) {
    (void)argc;
    if (args[0].type!=VALUE_TENSOR || args[1].type!=VALUE_TENSOR ||
        args[0].tensor->rank<2 || args[1].tensor->rank<2)
        return fail("バッチ行列積は両方を2次元以上のテンソルにしてください");
    const Tensor *a=args[0].tensor,*b=args[1].tensor;
    int na=a->rank-2,nb=b->rank-2,batch=na>nb?na:nb;
    int m=a->shape[na],k=a->shape[na+1],n=b->shape[nb+1];
    int dims[TENSOR_RANK_MAX],sa[TENSOR_RANK_MAX],sb[TENSOR_RANK_MAX];
    if (k!=b->shape[nb] || !broadcast(na,a->shape,nb,b->shape,dims,sa,sb))
        return fail("matmul の内側の次元または先頭のバッチ形状が一致しません");
    dims[batch]=m;
    dims[batch+1]=n;
    Value out=allocate(batch+2,dims);
    if (out.type!=VALUE_TENSOR) return out;
    for (int h=0;h<out.tensor->count/(m*n);h++) {
        const double *left=a->data+locate(h,batch,dims,sa)*m*k;
        const double *right=b->data+locate(h,batch,dims,sb)*k*n;
        double *target=out.tensor->data+h*m*n;
        for (int i=0;i<m;i++) for (int j=0;j<k;j++) {
            double scale=left[i*k+j];
            for (int l=0;l<n;l++) target[i*n+l]+=scale*right[j*n+l];
        }
    }
    return out;
}
