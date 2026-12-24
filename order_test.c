// clang -O2 -ffunction-sections order_test.c -o order_test.exe -Xlinker /opt:ref
#include <assert.h>
#define lens_run static unused_launch
#include "win.c"
static void weight(U row, Q size) {
    Found file={.size=size,.disk=size,.n=1,.name="a"};
    assert(publish(row,&file,1,0,0));
}
static void verify(const U *ids,U n){
    snapshot(100);
    assert(snap.count==n);
    for(U i=0;i<n;i++)assert(snap.rows[i].id==ids[i]);
}
int main(void){
    branches=reserve(100001ull*sizeof(Branch)+4096*sizeof(Branch));
    for(U id=0;id<=4;id++){
        assert(add("a",1,DIR,0));
        assert(branch(id,id>2?1:0));
    }
    branches[1].open=1;
    weight(3,100);weight(4,101);weight(2,500);
    verify((U[]){0,2,1,4,3},5);
    weight(3,400);
    verify((U[]){0,1,3,4,2},5);
    assert(branches[1].open);
    liveAscending=1;
    verify((U[]){0,2,1,4,3},5);
    assert(add("a",1,DIR,0));assert(branch(5,0));
    verify((U[]){0,5,2,1,4,3},6);
    liveAscending=0;
    verify((U[]){0,1,3,4,2,5},6);
    for(U i=6;i<100001;i++){
        assert(branch(i,0));
        branches[i].bytes=(Q)rand()*10000000000ULL;
    }
    for(int pass=0;pass<4;pass++){
        liveAscending=pass%2;
        orderChildren(branches);
        U last=0,n=0;
        for(U k=branches[0].first;k;k=branches[k].next){
            if(last)assert(beforeOrEqual(last,k));
            last=k;assert(++n<=99998);
        }
        assert(n==99998 && last==branches[0].last);
    }
    puts("OK dynamic size changes, nested, reversed, late inserts and 99998 siblings");
    return 0;
}

