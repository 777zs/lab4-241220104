// 演示数据装载：一份能覆盖九个界面与八类拒绝场景的
// 初始数据。报告第 5 章的运行记录就是在这份数据上产生
// 的（见 5.3 节）。
#ifndef SRC_INFRA_SEED_H_
#define SRC_INFRA_SEED_H_

#include <cstdint>
#include <string>

#include "domain/domain.h"

struct SeedInfo {
  int accounts;
  int activities;
  int sessions;
  int ticketTypes;
  int enrollments;
  int64_t activityOpen;     // 报名中（含免费票与收费票）
  int64_t activityTiny;     // 名额极小，用来演示候补与递补
  int64_t activityReview;   // 待审核
  int64_t activityDraft;    // 草稿
  int64_t ticketFree;
  int64_t ticketPaid;
  int64_t ticketTiny;
  SeedInfo()
      : accounts(0),
        activities(0),
        sessions(0),
        ticketTypes(0),
        enrollments(0),
        activityOpen(0),
        activityTiny(0),
        activityReview(0),
        activityDraft(0),
        ticketFree(0),
        ticketPaid(0),
        ticketTiny(0) {}
};

// 幂等：重复调用会先清空内存表再重建，便于测试各自独
// 立跑
SeedInfo LoadSeedData(class Repository* repo);

// 造一条已签到的记录，供撤销签到审批演示
std::string SeedCheckedInEnrollment(class Repository* repo, int64_t activityId,
                                   const std::string& name,
                                   const std::string& phone);

#endif  // SRC_INFRA_SEED_H_
