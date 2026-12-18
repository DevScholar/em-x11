declare i1 @llvm.coro.done(ptr)
declare void @llvm.coro.resume(ptr)
declare ptr @llvm.coro.promise(ptr, i32, i1)

define i32 @driver(ptr %handle) {
entry:
  %promise = call ptr @llvm.coro.promise(ptr %handle, i32 4, i1 false)
  %done = call i1 @llvm.coro.done(ptr %handle)
  br i1 %done, label %exit, label %step
step:
  call void @llvm.coro.resume(ptr %handle)
  br label %exit
exit:
  %loaded = load i32, ptr %promise
  ret i32 %loaded
}
