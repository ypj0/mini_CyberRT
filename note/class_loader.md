# ClassLoader 动态库加载

## 1. 功能范围

`class_loader` 解决的问题是：主程序在编译时只知道抽象基类，不知道具体实现类
位于哪个共享库；程序运行后加载共享库，按类名创建实现对象。

它与 CMW 保持相同的公开用法：

- `SharedLibrary` 封装 `dlopen`、`dlsym` 和 `dlclose`。
- `ClassLoader` 管理一个共享库的加载次数，并按基类查询、创建实现对象。
- `ClassLoaderManager` 管理多个共享库，可以按类名或库路径创建对象。
- `CLASS_LOADER_REGISTER_CLASS(Derived, Base)` 在共享库加载时注册实现类。

与 CMW 原实现相比，主程序和插件共享同一个注册表；创建出来的对象会持有
动态库状态，因此先卸载库、后销毁对象也不会调用已经解除映射的代码。

## 2. 目录与模块

| 文件 | 职责 |
| --- | --- |
| `shared_library/shared_library.*` | 保存 `dlopen` 句柄和 `dlsym` 操作 |
| `shared_library/exceptions.h` | 库重复加载、加载失败和符号不存在异常 |
| `utility/class_loader_utility.*` | 全局库表、工厂表、当前加载库标记 |
| `class_loader.*` | 单个库的引用计数和对象创建 |
| `class_loader_manager.*` | 多库管理和跨库查找 |
| `class_loader_register_macro.h` | 在插件静态初始化期间注册类 |

注册表和插件必须看到同一份实例。因此 `mini_cybert_class_loader` 构建为共享
库，主程序测试和测试插件都链接它。如果两边各自静态链接一份实现，插件注册到
自己的表里，主程序无法查询到这些类。

## 3. 一次完整加载和创建流程

```text
ClassLoaderManager::LoadLibrary
→ 规范化库路径
→ utility::GetOrLoadLibrary
→ SharedLibrary::Load / dlopen
→ 插件静态初始化执行 CLASS_LOADER_REGISTER_CLASS
→ RegisterClass<Derived, Base>
→ 记录 base type、class name、library token 和创建函数
→ ClassLoader::CreateClassObj<Base>("Derived")
→ 按基类类型和 library token 找工厂
→ 调用工厂得到 Base*
→ 包装成 shared_ptr，并让 deleter 持有 LoadedLibrary
```

类工厂记录的不是 `std::function`，而是普通函数指针。`std::function` 的类型
擦除管理器可能位于插件代码中，插件卸载后销毁它会有风险；普通函数指针记录的
析构不依赖插件代码。

## 4. 类型信息如何匹配

`GetValidClassNames<Base>` 和 `CreateClassObj<Base>` 使用
`typeid(Base).name()` 查找同一个基类。

插件和主程序编译出来的 C++ 类类型可能拥有不同的 RTTI 对象地址。直接比较
`type_info` 指针不可靠。这里保存类型名称字符串，用名称建立统一的查找键。

类名使用注册宏生成：

```cpp
CLASS_LOADER_REGISTER_CLASS(Circle, PluginBase);
```

宏为 `Circle` 创建工厂，并把 `"Circle"` 和基类名称写入注册表。实际业务中
如果类名需要跨版本稳定，可以继续使用宏，也可以直接调用
`RegisterClass<Derived, Base>("stable_name")`。

## 5. 为什么返回对象要持有共享库

实现类的构造函数、虚函数和虚析构函数都在插件中。只有保证对象存活期间插件
仍处于映射状态，销毁对象才是安全的。

`CreateClassObj<Base>` 返回：

```cpp
std::shared_ptr<Base>(
    object,
    [library](Base* value) {
      delete value;
    });
```

删除顺序是：

1. 自定义 deleter 执行 `delete value`，调用插件中的虚析构函数。
2. deleter 被销毁，释放它捕获的 `LoadedLibrary`。
3. 如果这是最后一个 `LoadedLibrary` 持有者，注册表先删除该库的工厂记录。
4. 注册表清理结束后执行 `dlclose`。

因此对象、`ClassLoader` 和注册表之间不会出现“库已卸载，但对象还在”的悬空
调用。

## 6. LoadedLibrary 的生命周期

同一个库路径只会创建一个 `LoadedLibrary`。它的持有者包括：

- `ClassLoader` 对象；
- 全局库表中的弱引用，用来复用已经加载的库；
- 该库创建出来的每个业务对象。

全局库表使用 `weak_ptr`，不会单独保住动态库。最后一个 `ClassLoader` 或对象
释放后，引用计数归零，自动进入卸载流程。

`ClassLoader` 仍保留 CMW 的 `LoadLibrary` 和 `UnloadLibrary` 调用方式。
`LoadLibrary` 增加该 `ClassLoader` 的引用计数，`UnloadLibrary` 减少计数并
返回剩余值。只有 `ClassLoader` 自己的计数和所有对象引用都消失，才会执行
`dlclose`。

## 7. 线程安全

动态库加载使用一把递归互斥量保护：

- 防止两个线程同时为同一个路径执行 `dlopen`。
- 执行 `dlopen` 的线程会回调插件注册函数，递归互斥量允许同一线程重入注册
  表。
- 其他线程必须等加载和静态注册全部完成后再查询。

已加载共享库的创建对象是在锁外调用，因此构造函数可以执行任意业务代码，不会
占住注册表锁。调用工厂之前，调用者已经持有 `LoadedLibrary` 的共享引用，库
不会在构造过程中被卸载。

## 8. ClassLoaderManager 的查找规则

`ClassLoaderManager` 以规范化后的库路径为键，同一个库不会被重复创建多个
`ClassLoader` 条目。

不指定库路径时，按当前已加载库的顺序查找包含该类名且基类匹配的库，找到后
创建对象。指定库路径时，只在对应库中查找。

如果多个库注册了同一个类名，不指定路径会选中第一个命中项；对类名有明确
归属要求时，应使用带库路径的创建接口。

## 9. 异常和失败语义

| 情况 | 行为 |
| --- | --- |
| 路径为空或 `dlopen` 失败 | `SharedLibrary` 抛 `LibraryLoadException` |
| 同一个 `SharedLibrary` 重复 Load | 抛 `LibraryAlreadyLoadedException` |
| 符号不存在 | `HasSymbol` 返回 false；`GetSymbol` 抛 `SymbolNotFoundException` |
| `ClassLoader` 构造加载失败 | 构造不抛，`IsLibraryLoaded()` 返回 false |
| `ClassLoaderManager::LoadLibrary` 失败 | 返回 false，不写入有效库表 |
| 类名不存在 | 返回空 `shared_ptr` |
| 插件中重复注册同名类 | 插件加载失败，管理器返回 false |

`SharedLibrary` 是可以独立使用的底层封装。直接在它上面 `dlopen` 插件时没有
`ClassLoader` 的库所有权，宏产生的注册会被跳过。需要按类名创建对象时，应
使用 `ClassLoader` 或 `ClassLoaderManager`。

## 10. 测试覆盖

`tests/class_loader_test.cpp` 和 `tests/class_loader/plugin.cpp` 使用真实
共享库验证：

- `SharedLibrary` 加载、卸载、符号查询和异常语义。
- 插件加载后能列出 `Circle` 和 `Rectangle`。
- 按基类创建具体对象并调用虚函数。
- 管理器按类名和库路径创建对象。
- 不存在的类返回空指针。
- 先卸载库、后使用并销毁对象仍然安全。
- 失败的共享库路径不会留下有效管理器条目。
