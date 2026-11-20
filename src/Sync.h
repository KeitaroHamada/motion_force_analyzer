// Sync.h
// サンプル時刻の異なる2チャンネルを共通の時刻グリッドに揃える。
//
// MC (例 120/240Hz) と床反力 (例 100Hz) はサンプル時刻がずれているため、
// 点数を揃えて並べるだけだと最大で 1 サンプル間隔ぶん時刻の違う値同士を
// 比較してしまう。ここでは両者が重なる区間に等間隔のグリッドを張り、
// それぞれを線形補間した値の組を作る。

#pragma once
#include <vector>

// tA/vA と tB/vB (いずれも時刻昇順) を周期 1/hz の共通グリッドに線形補間する。
// maxGap [s] より長いサンプル間隔(トラッキングロスト等)をまたぐ点は作らない。
// 戻り値: 生成した点数。outT/outA/outB は上書きされる。
size_t resampleCommon(const std::vector<double>& tA, const std::vector<double>& vA,
                      const std::vector<double>& tB, const std::vector<double>& vB,
                      double hz, double maxGap,
                      std::vector<double>& outT,
                      std::vector<double>& outA, std::vector<double>& outB);
