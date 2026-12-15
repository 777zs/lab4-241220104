-- 活动票务与报名系统：建表脚本
-- 依据实验二《需求分析规格说明》表 7 的 14 张表逐字段落库；
-- 原型程序用同名 CSV 文件模拟这些表（见 src/infra/csv_store.cpp）。
-- 目标库：MySQL 8.0，字符集 utf8mb4（手机号与中文姓名需要多字节）。

SET NAMES utf8mb4;

-- 1 账号表：四类角色共用一张表，role 区分（实验二类图 Account 的泛化）
CREATE TABLE account (
  account_id      BIGINT       NOT NULL AUTO_INCREMENT,
  phone           VARCHAR(11)  NOT NULL COMMENT '登录名，11 位手机号',
  name            VARCHAR(32)  NOT NULL,
  role            TINYINT      NOT NULL COMMENT '0 参与者 1 组织者 2 检票人员 3 管理员',
  password_hash   CHAR(64)     NOT NULL COMMENT 'SHA-256(口令+盐) 迭代 1000 次',
  password_salt   CHAR(16)     NOT NULL,
  failed_attempts TINYINT      NOT NULL DEFAULT 0 COMMENT 'REQ-028 连续失败次数',
  locked_until    BIGINT       NOT NULL DEFAULT 0 COMMENT 'REQ-028 锁定截止时刻',
  enabled         TINYINT(1)   NOT NULL DEFAULT 1,
  club            VARCHAR(64)  NULL COMMENT '组织者所属社团',
  qualification   TINYINT      NULL COMMENT '资质：0 待提交 1 待审核 2 已通过 3 已驳回',
  authorized_activity BIGINT   NULL COMMENT '检票人员的授权活动范围（REQ-025）',
  PRIMARY KEY (account_id),
  UNIQUE KEY uk_account_phone (phone),
  KEY idx_account_role (role, qualification)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COMMENT='账号（REQ-001、REQ-002、REQ-025、REQ-028）';

-- 2 资质审核记录（REQ-025）
CREATE TABLE qualification_review (
  review_id     BIGINT      NOT NULL AUTO_INCREMENT,
  organizer_id  BIGINT      NOT NULL,
  materials     VARCHAR(512) NOT NULL COMMENT '提交的材料说明',
  result        TINYINT     NOT NULL DEFAULT 0 COMMENT '0 通过 1 驳回',
  reason        VARCHAR(255) NULL COMMENT '驳回必填',
  submit_time   BIGINT      NOT NULL,
  handle_time   BIGINT      NULL,
  handler_id    BIGINT      NULL,
  PRIMARY KEY (review_id),
  KEY idx_qual_organizer (organizer_id, submit_time)
) ENGINE=InnoDB COMMENT='组织者资质审核';

-- 3 活动主表（REQ-003、REQ-004、REQ-010、REQ-023）
CREATE TABLE activity (
  activity_id     BIGINT       NOT NULL AUTO_INCREMENT,
  organizer_id    BIGINT       NOT NULL,
  title           VARCHAR(64)  NOT NULL,
  category        VARCHAR(32)  NOT NULL,
  club            VARCHAR(64)  NULL,
  campus          VARCHAR(16)  NOT NULL COMMENT '校区，决定冲突校验口径',
  intro           VARCHAR(512) NULL,
  status          TINYINT      NOT NULL COMMENT '0 草稿 1 待审核 2 已发布 3 报名中 4 已截止 5 已结束 6 已取消',
  enroll_start    BIGINT       NOT NULL COMMENT '报名开始（服务器时间戳，秒）',
  enroll_end      BIGINT       NOT NULL COMMENT '报名截止',
  replacement_on  TINYINT(1)   NOT NULL DEFAULT 1 COMMENT 'REQ-009 是否开放候补',
  version         INT          NOT NULL DEFAULT 1 COMMENT 'REQ-023 页面版本',
  created_at      BIGINT       NOT NULL,
  PRIMARY KEY (activity_id),
  KEY idx_activity_browse (status, enroll_end, campus),
  KEY idx_activity_organizer (organizer_id, status),
  CONSTRAINT fk_activity_organizer FOREIGN KEY (organizer_id) REFERENCES account (account_id)
) ENGINE=InnoDB COMMENT='活动';

-- 4 场次（REQ-003）
CREATE TABLE activity_session (
  session_id    BIGINT      NOT NULL AUTO_INCREMENT,
  activity_id   BIGINT      NOT NULL,
  seq_no        TINYINT     NOT NULL COMMENT '同一活动内的场次序号',
  begin_time    BIGINT      NOT NULL,
  end_time      BIGINT      NOT NULL,
  venue         VARCHAR(64) NOT NULL,
  PRIMARY KEY (session_id),
  UNIQUE KEY uk_session_seq (activity_id, seq_no),
  KEY idx_session_begin (begin_time),
  CONSTRAINT fk_session_activity FOREIGN KEY (activity_id) REFERENCES activity (activity_id)
) ENGINE=InnoDB COMMENT='场次，同校区时间重叠视为冲突';

-- 5 票档（REQ-005、REQ-007、REQ-022）
CREATE TABLE ticket_type (
  ticket_type_id   BIGINT      NOT NULL AUTO_INCREMENT,
  session_id       BIGINT      NOT NULL,
  activity_id      BIGINT      NOT NULL,
  name             VARCHAR(32) NOT NULL,
  total_count      INT         NOT NULL COMMENT '名额总数',
  remaining_count  INT         NOT NULL COMMENT '唯一可变的剩余名额（REQ-019）',
  price            DECIMAL(8,2) NOT NULL DEFAULT 0.00 COMMENT '0 表示免费票',
  per_user_limit   TINYINT     NOT NULL DEFAULT 1 COMMENT '每人限购张数',
  stopped          TINYINT(1)  NOT NULL DEFAULT 0 COMMENT '停售标记',
  version          INT         NOT NULL DEFAULT 1 COMMENT '页面版本号，任何改动都自增',
  hold_for_manual  TINYINT(1)  NOT NULL DEFAULT 0 COMMENT '对账不一致时暂停新报名（REQ-032）',
  PRIMARY KEY (ticket_type_id),
  UNIQUE KEY uk_ticket_name (session_id, name),
  KEY idx_ticket_activity (activity_id),
  -- REQ-027 守恒式的数据库侧兜底
  CONSTRAINT ck_ticket_remaining CHECK (remaining_count >= 0 AND remaining_count <= total_count),
  CONSTRAINT ck_ticket_limit CHECK (per_user_limit >= 1),
  CONSTRAINT fk_ticket_session FOREIGN KEY (session_id) REFERENCES activity_session (session_id)
) ENGINE=InnoDB COMMENT='票档';

-- 6 报名记录（REQ-006、REQ-007、REQ-008、REQ-020、REQ-024）
CREATE TABLE enrollment (
  enroll_no          VARCHAR(16)  NOT NULL COMMENT '报名编号，如 E-1001',
  activity_id        BIGINT       NOT NULL,
  session_id         BIGINT       NOT NULL,
  ticket_type_id     BIGINT       NOT NULL,
  participant_id     BIGINT       NOT NULL,
  participant_name   VARCHAR(32)  NOT NULL,
  participant_phone  VARCHAR(11)  NOT NULL COMMENT '存明文，出口按场景脱敏（REQ-029）',
  status             TINYINT      NOT NULL COMMENT '0 待支付 1 已确认 2 候补中 3 递补待确认 4 已签到 5 已缺席 6 已取消 7 已退款 8 候补已结束',
  quantity           TINYINT      NOT NULL DEFAULT 1,
  paid_amount        DECIMAL(8,2) NOT NULL DEFAULT 0.00 COMMENT '提交时按单价快照（REQ-007）',
  request_token      CHAR(16)     NOT NULL COMMENT 'REQ-020 幂等键，唯一约束兜底',
  page_version       INT          NOT NULL COMMENT 'REQ-023 提交时携带的页面版本',
  entry_code         VARCHAR(24)  NULL COMMENT '编号+校验位，不接闸机',
  submit_time        BIGINT       NOT NULL,
  cancel_time        BIGINT       NULL,
  cancel_reason      VARCHAR(128) NULL,
  checkin_time       BIGINT       NULL,
  checkin_operator   BIGINT       NULL,
  notify_time        BIGINT       NULL COMMENT 'REQ-021 递补通知时刻，服务器计时',
  overdue_times      TINYINT      NOT NULL DEFAULT 0 COMMENT 'REQ-021 逾期次数',
  PRIMARY KEY (enroll_no),
  UNIQUE KEY uk_enroll_token (request_token),
  KEY idx_enroll_participant (participant_id, status),
  KEY idx_enroll_ticket (ticket_type_id, status),
  CONSTRAINT fk_enroll_ticket FOREIGN KEY (ticket_type_id) REFERENCES ticket_type (ticket_type_id),
  CONSTRAINT fk_enroll_account FOREIGN KEY (participant_id) REFERENCES account (account_id)
) ENGINE=InnoDB COMMENT='报名记录';

-- 7 候补队列位置（REQ-009、REQ-021）
CREATE TABLE waitlist_position (
  ticket_type_id  BIGINT  NOT NULL,
  enroll_no       VARCHAR(16) NOT NULL,
  position        INT     NOT NULL COMMENT '队首为 1，取消后重排',
  blocked         TINYINT(1) NOT NULL DEFAULT 0 COMMENT '连续两次逾期，本轮不再递补',
  queue_closed    TINYINT(1) NOT NULL DEFAULT 0,
  PRIMARY KEY (ticket_type_id, position),
  UNIQUE KEY uk_waitlist_enroll (ticket_type_id, enroll_no),
  CONSTRAINT fk_waitlist_enroll FOREIGN KEY (enroll_no) REFERENCES enrollment (enroll_no)
) ENGINE=InnoDB COMMENT='候补队列';

-- 8 撤销签到申请（REQ-011：检票人员申请，管理员执行）
CREATE TABLE revoke_request (
  request_id    BIGINT       NOT NULL AUTO_INCREMENT,
  enroll_no     VARCHAR(16)  NOT NULL,
  activity_id   BIGINT       NOT NULL,
  applicant_id  BIGINT       NOT NULL,
  admin_id      BIGINT       NULL,
  reason        VARCHAR(255) NOT NULL,
  executed      TINYINT(1)   NOT NULL DEFAULT 0,
  apply_time    BIGINT       NOT NULL,
  handle_time   BIGINT       NULL,
  PRIMARY KEY (request_id),
  KEY idx_revoke_pending (executed, apply_time)
) ENGINE=InnoDB COMMENT='撤销签到申请';

-- 9 延长报名期限申请（REQ-010、REQ-016）
CREATE TABLE extension_request (
  request_id    BIGINT       NOT NULL AUTO_INCREMENT,
  activity_id   BIGINT       NOT NULL,
  applicant_id  BIGINT       NOT NULL,
  new_deadline  BIGINT       NOT NULL,
  reason        VARCHAR(255) NOT NULL,
  result        TINYINT      NULL,
  apply_time    BIGINT       NOT NULL,
  handle_time   BIGINT       NULL,
  handler_id    BIGINT       NULL,
  PRIMARY KEY (request_id),
  KEY idx_extension_pending (result, apply_time)
) ENGINE=InnoDB COMMENT='延长报名申请';

-- 10 关键信息变更（REQ-026）
CREATE TABLE key_info_change (
  change_id     BIGINT       NOT NULL AUTO_INCREMENT,
  activity_id   BIGINT       NOT NULL,
  field_name    VARCHAR(32)  NOT NULL,
  old_value     VARCHAR(255) NOT NULL,
  new_value     VARCHAR(255) NOT NULL,
  critical      TINYINT(1)   NOT NULL DEFAULT 1,
  result        TINYINT      NULL,
  reason        VARCHAR(255) NULL,
  submit_time   BIGINT       NOT NULL,
  handle_time   BIGINT       NULL,
  handler_id    BIGINT       NULL,
  PRIMARY KEY (change_id),
  KEY idx_keychange_pending (result, submit_time)
) ENGINE=InnoDB COMMENT='关键信息变更申请';

-- 11 应退款名单（REQ-008、REQ-012、REQ-031）
CREATE TABLE refund_list (
  refund_id     BIGINT       NOT NULL AUTO_INCREMENT,
  enroll_no     VARCHAR(16)  NOT NULL,
  activity_id   BIGINT       NOT NULL,
  amount        DECIMAL(8,2) NOT NULL,
  marked        TINYINT(1)   NOT NULL DEFAULT 0 COMMENT '组织者线下退款后标记',
  create_time   BIGINT       NOT NULL,
  mark_time     BIGINT       NULL,
  PRIMARY KEY (refund_id),
  UNIQUE KEY uk_refund_enroll (enroll_no),
  KEY idx_refund_activity (activity_id, marked)
) ENGINE=InnoDB COMMENT='应退款名单，系统只登记不做线上退款';

-- 12 名单导出快照（REQ-013、REQ-029）
CREATE TABLE export_snapshot (
  snapshot_id       VARCHAR(32) NOT NULL,
  activity_id       BIGINT      NOT NULL,
  requester_id      BIGINT      NOT NULL,
  data_time_point   BIGINT      NOT NULL COMMENT '同一时点取数（REQ-013）',
  download_expire   BIGINT      NOT NULL COMMENT '导出后 30 分钟（REQ-029）',
  row_count         INT         NOT NULL,
  filter_desc       VARCHAR(255) NULL,
  file_path         VARCHAR(255) NOT NULL,
  PRIMARY KEY (snapshot_id),
  KEY idx_snapshot_activity (activity_id, data_time_point)
) ENGINE=InnoDB COMMENT='名单快照元数据';

-- 13 站内通知（REQ-010、REQ-021、REQ-026、REQ-035）
CREATE TABLE notice (
  notice_id   BIGINT       NOT NULL AUTO_INCREMENT,
  user_id     BIGINT       NOT NULL,
  type        TINYINT      NOT NULL COMMENT '0 递补 1 关键变更 2 延长 3 活动取消 4 审核结果',
  title       VARCHAR(64)  NOT NULL,
  body        VARCHAR(512) NOT NULL,
  create_time BIGINT       NOT NULL,
  read_flag   TINYINT(1)   NOT NULL DEFAULT 0,
  PRIMARY KEY (notice_id),
  KEY idx_notice_user (user_id, read_flag, create_time)
) ENGINE=InnoDB COMMENT='站内通知；短信邮件为预留渠道';

-- 14 操作日志：只允许 INSERT 与 SELECT（REQ-015、REQ-028）
CREATE TABLE audit_log (
  log_id      BIGINT       NOT NULL AUTO_INCREMENT,
  type        TINYINT      NOT NULL COMMENT '十三类：登录/注册/解锁/活动创建/活动审核/名额调整/报名提交/取消报名/递补确认/收款标记/签到核验/撤销签到/名单导出',
  operator_id BIGINT       NOT NULL COMMENT '0 表示系统或定时任务',
  object_id   VARCHAR(32)  NOT NULL COMMENT '活动号/报名编号/申请号',
  result      VARCHAR(32)  NOT NULL COMMENT '成功或拒绝（原因）',
  detail      VARCHAR(255) NULL,
  happen_time BIGINT       NOT NULL,
  PRIMARY KEY (log_id),
  KEY idx_log_query (type, operator_id, happen_time),
  KEY idx_log_object (object_id)
) ENGINE=InnoDB COMMENT='操作日志，保留一年后归档';

-- 数据库账号权限：应用账号对 audit_log 只给 INSERT/SELECT，
-- 不给 UPDATE/DELETE，从权限层面保证日志不可改（REQ-015）。
-- GRANT INSERT, SELECT ON ticket_sys.audit_log TO 'app_rw'@'%';
-- REVOKE UPDATE, DELETE ON ticket_sys.audit_log FROM 'app_rw'@'%';
