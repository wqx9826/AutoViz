# 客户端内置只读解析库

两个库随源码离线构建，无需安装系统包、命令行工具或运行时 DLL。发布包附带 licenses 目录。

- zstd 1.5.7，采用 BSD-3-Clause。来自 https://codeload.github.com/facebook/zstd/tar.gz/refs/tags/v1.5.7 ，归档 SHA-256 为 `37d7284556b20954e56e1ca85b80226768902e2edabd3b649e9e72c0c9012ee3`。在上游 build/single_file_libs 执行 create_single_file_decoder.sh 生成 zstddeclib.c，另取 lib/zstd.h 和 LICENSE。
- libyaml 0.2.5，MIT。来自 https://codeload.github.com/yaml/libyaml/tar.gz/refs/tags/0.2.5 ，归档 SHA-256 为 `fa240dbf262be053f3898006d502d514936c818e422afdcf33921c63bed9bf2e`。仅包含加载 YAML 文档所需的源文件、头文件与 License。清理了源码中的行尾空格和文件末尾空行。
