# PC Port


```shell
make -j4 && ./headhunter
```

```shell
make -j$(nproc) && ./headhunter 2>&1
```

```shell
cd Headhunter/pc_port && mkdir build && cd build && cmake .. && make
```