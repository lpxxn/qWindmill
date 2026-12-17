#include "query_plan.h"

#include "device_catalog.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

namespace {
QList<QueryBlock> planAllBlocks()
{
    struct UnitSpan {
        quint8 unitId = 0;
        int totalRegisters = 0;
    };
    QList<UnitSpan> groups;
    QHash<quint8, int> indexByUnit;
    for (const auto &device : deviceDefinitions()) {
        const int end = int(device.startAddress) + 49;
        if (!indexByUnit.contains(device.unitId)) {
            indexByUnit.insert(device.unitId, groups.size());
            groups.append({device.unitId, end});
            continue;
        }
        UnitSpan &group = groups[indexByUnit.value(device.unitId)];
        if (end > group.totalRegisters)
            group.totalRegisters = end;
    }

    QList<QueryBlock> blocks;
    for (const auto &group : groups) {
        for (int start = 0; start < group.totalRegisters; start += 98) {
            const int quantity = std::min(98, group.totalRegisters - start);
            blocks.append({quint16(start), quint16(quantity), group.unitId});
        }
    }
    return blocks;
}

std::optional<QueryBlock> blockForDevice(const DeviceDefinition &device, const QList<QueryBlock> &blocks)
{
    for (const auto &block : blocks) {
        if (block.unitId != device.unitId)
            continue;
        const int end = int(block.start) + block.quantity;
        if (device.startAddress >= block.start && int(device.startAddress) < end)
            return block;
    }
    return std::nullopt;
}
} // namespace

std::optional<QueryPlan> makeQueryPlan(const QString &input, QString *error)
{
    const auto tokens = input.split(QRegularExpression(QStringLiteral("[,，\\s]+")), Qt::SkipEmptyParts);
    if (tokens.isEmpty()) {
        if (error)
            *error = QStringLiteral("请输入至少一个设备 Address，例如 1 或 1,2,39。");
        return std::nullopt;
    }

    QueryPlan plan;
    QSet<int> seenAddresses;
    QSet<int> seenBlocks;
    const auto allBlocks = planAllBlocks();

    for (const auto &token : tokens) {
        bool numeric = false;
        const int address = token.toInt(&numeric, 10);
        const auto definition = numeric ? deviceByAddress(address) : std::nullopt;
        if (!definition) {
            if (error)
                *error = QStringLiteral("无效的设备 Address：%1；请输入设备清单中的十进制地址。").arg(token);
            return std::nullopt; // 全部先校验，避免部分地址已读取后才发现错误。
        }
        if (seenAddresses.contains(address))
            continue;
        seenAddresses.insert(address);
        plan.requestedAddresses.append(address);

        // 寄存器地址只在设备所属单元内有效。同一单元内相邻两台设备
        // 共用一个 98 寄存器块；单元 1 的最后一台仍是 1862/49 的短块。
        const auto block = blockForDevice(*definition, allBlocks);
        if (!block) {
            if (error)
                *error = QStringLiteral("设备 Address %1 没有对应的读取批次。").arg(address);
            return std::nullopt;
        }
        const int blockKey = (int(block->unitId) << 16) | int(block->start);
        if (seenBlocks.contains(blockKey))
            continue; // 输入 1 和 2 时只发送单元 01 的 0x0000/98 一条请求。
        seenBlocks.insert(blockKey);
        plan.blocks.append(*block);
    }
    return plan;
}
