# zjuNetSB

```text
       _       _   _      _   ____  ____
 ____ (_)_   _| \ | | ___| |_/ ___|| __ )
|_  / | | | | |  \| |/ _ \ __\___ \|  _ \
 / /  | | |_| | |\  |  __/ |_ ___) | |_) |
/___|_/ |\__,_|_| \_|\___|\__|____/|____/
    |__/   ZJU Network Socket Bridge
```

**ZJU Network Socket Bridge** — 面向浙江大学（ZJU）校园有线网的 Linux 纯 L2TP 内核套接字桥接客户端。使用 PPP 账号和密码拨号，无需预共享密钥（PSK）。客户端不建立 IPsec 加密层。传输敏感数据时，请使用 HTTPS 或 SSH 等加密协议。

Python 版和 C 版共用启动脚本、配置文件和 systemd 服务。两版都在用户态完成隧道协商与保活，并将数据通道桥接给 Linux 内核 `pppol2tp` 转发，由 pppd 负责认证并创建虚拟网卡 `zjuNetSB0`。

## 目录结构

```text
zjuNetSB/
├── .env.example             # 环境变量空白模板
├── Makefile                 # 构建、离线测试与安装入口
├── src/
│   ├── tunnel.py            # Python 版 L2TP 控制面与内核套接字桥接
│   └── tunnel.c             # C11 版 L2TP 控制面与内核套接字桥接
├── scripts/
│   ├── zjuNetSB             # 启动、状态检查与配置校验脚本
│   └── 90-zjuNetSB          # pppd ip-up 默认路由脚本
├── systemd/
│   └── zjuNetSB.service     # systemd 守护服务单元
└── tests/
    ├── test_control.py      # 离线控制报文与 .env 解析安全测试
    └── test_control.c       # C 版套接字对离线测试桩
```

## 1. 准备环境

以下命令适用于 Ubuntu 22.04。请在项目目录执行。Windows 不能直接运行该客户端。

```bash
sudo apt update
sudo apt install ppp iproute2 dnsutils util-linux make python3
sudo modprobe l2tp_ppp
ls -l /dev/ppp
find /usr/lib/pppd -name pppol2tp.so
```

构建 C 版时还需安装编译器和 Linux 头文件。

```bash
sudo apt install build-essential linux-libc-dev
```

拨号后，路由脚本会添加优先级为 5 的 IPv4 默认路由（`default dev zjuNetSB0 metric 5`）。拨号前请确认 ZJU 校园内网网段（通常为 `10.0.0.0/8`，涵盖内网 DNS `10.10.0.21`、LNS 节点池 `10.0.2.0/24` 以及各校区实验室网段）已通过物理网卡网关配置了独立静态路由，否则默认路由切换后会导致 SSH 中断或 L2TP 底层断流：

```bash
ip -4 route show 10.0.0.0/8
# 若尚未配置内网路由，请先按本机物理网关补齐，例如：
# sudo ip -4 route replace 10.0.0.0/8 via <本机内网网关,如10.x.x.1> dev <物理网卡>
```

不要让其他拨号程序同时连接同一账号。

## 2. 选择版本

| 操作 | Python | C |
| --- | --- | --- |
| 构建 | `make py` | `make c` |
| 离线测试 | `make test-py` | `make test-c` |
| 安装 | `sudo make install-py` | `sudo make install-c` |

`make` 构建两个版本。`make test` 运行全部离线测试。`sudo make install` 默认安装 Python 版。C 版运行时无需 Python，离线测试需要 Python。

首次使用可执行以下命令。

```bash
make test-py
sudo make install-py
```

安装会写入 `/usr/local/lib/zjuNetSB/`、`/etc/systemd/system/zjuNetSB.service` 和 `/etc/ppp/ip-up.d/90-zjuNetSB`。安装不会自动拨号，也不会覆盖已有的 `/etc/zjuNetSB/.env`。

## 3. 填写 .env（ZJU 常用参数）

服务只读取 `/etc/zjuNetSB/.env`。首次安装时，从空白模板创建配置。已有配置时直接编辑。

```bash
sudo test -e /etc/zjuNetSB/.env || sudo install -m 600 -o root -g root .env.example /etc/zjuNetSB/.env
sudoedit /etc/zjuNetSB/.env
sudo /usr/local/lib/zjuNetSB/zjuNetSB check-env
```

| 字段 | 说明 | ZJU 常用填写值 / 示例 |
| --- | --- | --- |
| `ZJUNETSB_DEVICE` | 连接校园内网的物理网卡名（`ip -br -4 addr` 查看） | 如 `eno1`、`eth0`、`ens20f2` |
| `ZJUNETSB_SOURCE_IP` | 该网卡的校园内网 IPv4 地址，不带子网掩码 | 如 `10.12.x.x` |
| `ZJUNETSB_DNS` | 能解析拨号服务器域名的校园内网 DNS | **`10.10.0.21`**（备用 `10.10.2.21`） |
| `ZJUNETSB_SERVER` | L2TP 服务器域名（或 LNS 节点 IP），不带协议和端口 | **`lns.zju.edu.cn`**（解析至 `10.0.2.x` 节点池） |
| `ZJUNETSB_USER` | ZJU VPN 账号，需保留速率套餐后缀 | 如 `学号@a`（50M 档）、`学号@c`、`学号@d` 或无后缀 |
| `ZJUNETSB_PASSWORD` | ZJU VPN 拨号密码 | 你的 VPN 密码 |

ZJU 参考配置示例（请将网卡、本机 IP 与账号密码替换为实际值）：

```ini
ZJUNETSB_DEVICE=eno1
ZJUNETSB_SOURCE_IP=10.12.0.10
ZJUNETSB_DNS=10.10.0.21
ZJUNETSB_SERVER=lns.zju.edu.cn
ZJUNETSB_USER=22xxxxxx@a
ZJUNETSB_PASSWORD=YourVpnPassword
```

每行写一个 `键=值`。等号两侧不加空格。值按原文读取，不加引号，不展开环境变量。密码可以包含空格、等号和井号，不能包含换行。以井号开头的整行是注释。

项目中的 `.env.example` 只包含字段名。如果在项目内准备配置，可用 `cp -n .env.example .env` 创建本地文件，再用 `chmod 600 .env` 限制访问。填写后用 `sudo install -m 600 -o root -g root .env /etc/zjuNetSB/.env` 更新服务配置。不要提交或分享真实配置。

从旧版迁移时，需在新文件中填写原有账号和网络信息。新版不再读取 xl2tpd 的配置。安装前先备份旧服务和程序。若旧服务仍在运行，先停止再替换。

## 4. 启动和管理

```bash
sudo systemctl daemon-reload
sudo systemctl enable --now zjuNetSB.service
systemctl status zjuNetSB.service --no-pager
ip -4 -br addr show zjuNetSB0
ip -4 route show default
```

成功时，`zjuNetSB0` 会获得公网或出口 IPv4 地址，默认路由中会出现 `default dev zjuNetSB0 metric 5`。如果系统已有优先级更高的路由或策略路由，用 `ip route get <目标地址>` 核对实际出口。

```bash
sudo systemctl restart zjuNetSB
sudo systemctl stop zjuNetSB
sudo systemctl start zjuNetSB
sudo systemctl disable --now zjuNetSB
```

以上命令分别用于重拨、停止、启动、停止并取消自启。客户端退出后，systemd 等待 30 秒再启动。手动停止服务不会触发重拨。修改 `.env` 后需要重启服务。

切换到 C 版会短暂中断 VPN。切回 Python 版时将安装命令改为 `sudo make install-py`。

```bash
make test-c
sudo systemctl stop zjuNetSB
sudo make install-c
sudo systemctl daemon-reload
sudo systemctl start zjuNetSB
cat /usr/local/lib/zjuNetSB/backend
```

## 5. 排查问题

| 现象 | 检查方法 |
| --- | --- |
| 服务启动失败 | `sudo journalctl -u zjuNetSB -n 50 --no-pager` |
| DNS 查询超时 | 用 `dig -b <本机10.x地址> @10.10.0.21 lns.zju.edu.cn A` 检查解析（可换 `@10.10.2.21` 对比） |
| 隧道协商失败 | 检查 `/run/zjuNetSB/client.log` 和到 `10.0.2.x` LNS 节点的 UDP 1701 路径 |
| PPP 认证失败 | 检查 `/run/zjuNetSB/ppp.log`、账号后缀（如 `@a`）和 VPN 密码 |
| 拨号后无法联网或 SSH 断开 | 检查 `ip -4 route show 10.0.0.0/8`、`ip rule`、`ip route` 和路由脚本执行权限 |

日志可能包含网络地址和用户名。分享前请脱敏。

## 6. 开发验证

```bash
make test
make install-c DESTDIR="$PWD/build/stage"
make clean
```

离线测试通过本机套接字模拟对端，检查控制消息、隧道编号、会话编号、保活应答和配置解析。测试不需要真实账号，不会发起拨号。`DESTDIR` 可将安装文件写入临时目录，便于检查目录结构。`make clean` 删除编译产物和临时缓存目录。
