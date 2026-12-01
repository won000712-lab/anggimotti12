#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdarg.h>
#include <time.h>
#include <windows.h>

// ==================== 게임 설정 ====================

#define MAX_LEVEL 12
#define EXP_BAR_WIDTH 20

#define DAMAGE_PER_STRENGTH 2

#define DODGE_PER_SPEED 0.5
#define MAX_DODGE_RATE 40.0
#define PLAYER_DODGE_PER_SPEED 0.75
#define PLAYER_MAX_DODGE_RATE 45.0

#define DEFAULT_ACCURACY 100.0
#define CRITICAL_CHANCE 10.0

#define DEFENSE_SCALE 100.0
#define PLAYER_BASE_DAMAGE_REDUCTION 10.0
#define DUNGEON_MIN_DEFENSE 6
#define MAX_DAMAGE_REDUCTION 75.0

// 연격 후속 타격 피해 배율
#define COMBO_FOLLOWUP_MULTIPLIER 0.5
#define GUARD_HEAL 10

// 전체 공격은 대상마다 기본 공격 피해의 50%를 적용한다.
#define GROUP_ATTACK_DAMAGE_MULTIPLIER 0.50

// ==================== 구조체 ====================

typedef struct {
    int hp;
    int max_hp;
    int strength;
    int speed;
    int luck;
    int money;
    int level;
    int exp;

    int final_damage;
    double dodge_rate;
    double accuracy;
} Character;

// 전투 상대 정보
typedef struct {
    const char *name;

    int level;
    int hp;
    int max_hp;

    int strength;
    int speed;
    int luck;

    int bonus_attack;
    int defense;

    double accuracy;
    double dodge_bonus;

    // 기본 스탯을 반영해 계산하는 수치
    int final_damage;
    double damage_reduction;
    double dodge_rate;

    // 처치 보상
    int exp_reward;
    int gold_reward;
    unsigned int monster_traits; // makeMonster()가 지정하는 전투 능력
} Enemy;

// ==================== 입력 및 출력 ====================

/*
 * 반환값:
 *  1 : 정상 입력
 *  0 : 입력 길이 초과
 * -1 : 입력 종료 또는 실패
 *
 * buffer는 유효한 배열이고 size는 2 이상이어야 한다.
 */
int readLine(char *buffer, int size)
{
    int ch;
    char *newline;

    if (fgets(buffer, size, stdin) == NULL) {
        buffer[0] = '\0';
        return -1;
    }

    newline = strchr(buffer, '\n');

    if (newline != NULL) {
        *newline = '\0';
        return 1;
    }

    ch = getchar();

    if (ch == '\n' || ch == EOF) {
        return 1;
    }

    while ((ch = getchar()) != '\n' && ch != EOF) {
    }

    buffer[0] = '\0';
    return 0;
}

void print_slow(const char *format, ...)
{
    char buf[1024];
    const char *str;
    va_list args;
    int result;

    va_start(args, format);
    result = vsnprintf(buf, sizeof(buf), format, args);
    va_end(args);

    if (result < 0) {
        return;
    }

    str = buf;

    int skip_animation = 0;
    while (*str != '\0') {
        putchar((unsigned char)*str);
        fflush(stdout);
        // Shift skips the typing effect for this line without entering text.
        if (!skip_animation && (GetAsyncKeyState(VK_SHIFT) & 0x8000)) {
            skip_animation = 1;
        }
        if (!skip_animation) Sleep(30);
        str++;
    }

    putchar('\n');
}

// ==================== 배드 엔딩 ====================

void badend1(void)
{
    print_slow("고십장 : 하늘 아래 고십장이 둘일 수는 없는 법이지");
    print_slow("깡!");
    print_slow("둔탁한 소리와 함께, 나는 내 몸의 중심을 잃었다.");
    print_slow("Bad ending1 ~이장사칭범~");
}

void badend2(void)
{
    print_slow("털썩");
    print_slow("체력 고갈로 인해 나는 쓰러지고 말았다");
    print_slow("눈 앞이 흐려진다..");
    print_slow("Bad ending2 ~체력 고갈로 인해 사망~");
}

void badend3(void)
{
    print_slow("스크롤을 펼치자 검은 글씨가 손목을 타고 올라왔다.");
    print_slow("IA : 고마워. 네가 직접 받아야만 완성되는 계약이었거든.");
    print_slow("IA는 요정의 모습을 벗고 마왕의 옥좌에 앉았다.");
    print_slow("Bad ending3 ~마왕의 계약~");
}

void hdend1(void);
// ==================== 공통 전투 계산 ====================

// 값을 지정 범위 안으로 제한
double clampDouble(double value, double minimum, double maximum)
{
    if (value < minimum) {
        return minimum;
    }

    if (value > maximum) {
        return maximum;
    }

    return value;
}

// 방어력에 따른 피해 경감률
double getDamageReduction(int defense)
{
    double reduction;

    if (defense <= 0) {
        return 0.0;
    }

    reduction =
        (double)defense /
        ((double)defense + DEFENSE_SCALE) * 100.0;

    return clampDouble(
        reduction,
        0.0,
        MAX_DAMAGE_REDUCTION
    );
}

// 확률 판정: chance는 퍼센트 단위
int rollChance(double chance)
{
    double roll;

    chance = clampDouble(chance, 0.0, 100.0);

    if (chance <= 0.0) {
        return 0;
    }

    if (chance >= 100.0) {
        return 1;
    }

    // 0 이상 100 미만
    roll = (double)rand() / ((double)RAND_MAX + 1.0) * 100.0;

    return roll < chance;
}

/*
 * 공격 결과:
 * 0 : 공격자의 적중 판정 실패
 * 1 : 상대가 회피
 * 2 : 명중
 *
 * 적중과 회피를 각각 판정한다.
 */
int checkAttackResult(double accuracy, double target_dodge)
{
    if (!rollChance(accuracy)) {
        return 0;
    }

    if (rollChance(target_dodge)) {
        return 1;
    }

    return 2;
}

// 방어력과 방어 행동을 반영한 피해 계산
static int calculateScaledDamage(
    int incoming_damage,
    double damage_reduction,
    double multiplier
)
{
    double damage;
    int result;

    if (incoming_damage <= 0) {
        return 0;
    }

    damage_reduction = clampDouble(
        damage_reduction,
        0.0,
        MAX_DAMAGE_REDUCTION
    );

    damage =
        incoming_damage *
        (1.0 - damage_reduction / 100.0);

    damage *= multiplier;

    // 모든 경감 효과 적용 후 한 번만 반올림
    result = (int)(damage + 0.5);

    if (result < 1) {
        result = 1;
    }

    return result;
}

static int applyGuardReduction(int damage, int is_guarding)
{
    if (!is_guarding) return damage;
    return damage / 2 + damage % 2;
}

static void healOnGuard(Character *player)
{
    int missing = player->max_hp - player->hp;
    int healed = missing < GUARD_HEAL ? missing : GUARD_HEAL;
    if (healed <= 0) return;
    player->hp += healed;
    print_slow("[방어 회복] HP %d 회복 (%d/%d)", healed, player->hp, player->max_hp);
}

int calculateDamage(
    int incoming_damage,
    double damage_reduction,
    int is_guarding
)
{
    return applyGuardReduction(calculateScaledDamage(incoming_damage, damage_reduction, 1.0), is_guarding);
}

// ==================== 캐릭터 전투 수치 ====================

void updateCombatStats(Character *p)
{
    p->final_damage = p->strength * DAMAGE_PER_STRENGTH;
    p->accuracy = DEFAULT_ACCURACY;
    p->dodge_rate = p->speed * PLAYER_DODGE_PER_SPEED;

    if (p->final_damage < 0) {
        p->final_damage = 0;
    }

    p->dodge_rate = clampDouble(
        p->dodge_rate,
        0.0,
        PLAYER_MAX_DODGE_RATE
    );

    p->accuracy = clampDouble(
        p->accuracy,
        0.0,
        100.0
    );
}

// 기존 방식으로 캐릭터가 받는 피해량만 계산
// 방어 행동은 적용하지 않는다.
int calculateReceivedDamage(Character *target, int incoming_damage)
{
    updateCombatStats(target);

    return calculateDamage(
        incoming_damage,
        0.0,
        0
    );
}

// ==================== 경험치 ====================

int getRequiredExp(int level)
{
    if (level >= MAX_LEVEL) {
        return 0;
    }

    return 11 + (level - 1) * 3;
}

void printExpBar(const Character *p)
{
    int required;
    int filled;
    int i;

    printf("EXP [");

    if (p->level >= MAX_LEVEL) {
        for (i = 0; i < EXP_BAR_WIDTH; i++) {
            putchar('=');
        }

        printf("] MAX LEVEL\n");
        return;
    }

    required = getRequiredExp(p->level);

    filled = (int)(
        (double)p->exp / required * EXP_BAR_WIDTH
    );

    if (filled < 0) {
        filled = 0;
    } else if (filled > EXP_BAR_WIDTH) {
        filled = EXP_BAR_WIDTH;
    }

    for (i = 0; i < EXP_BAR_WIDTH; i++) {
        putchar(i < filled ? '=' : '-');
    }

    printf("] %d / %d\n", p->exp, required);
}

// ==================== 캐릭터 상태 ====================

void printCharacterInfo(Character *p, const char *name)
{
    updateCombatStats(p);

    print_slow("\n--- [%s의 정보] ---", name);

    printf(
        "Lv. %d / %d | 골드: %d 골드\n",
        p->level,
        MAX_LEVEL,
        p->money
    );

    printf(
        "체력: %d/%d | 근력: %d | 민첩: %d | 행운: %d\n",
        p->hp,
        p->max_hp,
        p->strength,
        p->speed,
        p->luck
    );

    printf("기본 방어율: %.1f%%\n", PLAYER_BASE_DAMAGE_REDUCTION);

    printf(
        "최종 공격 데미지: %d\n",
        p->final_damage
    );

    printf(
        "회피율: %.1f%% (최대 %.1f%%) | 적중률: %.1f%%\n",
        p->dodge_rate,
        PLAYER_MAX_DODGE_RATE,
        p->accuracy
    );

    printExpBar(p);
}

void distributePointsRandomly(Character *p, int total_points)
{
    int remaining;
    int str_pt;
    int speed_pt;
    int luck_pt;

    if (total_points <= 0) {
        return;
    }

    remaining = total_points;

    str_pt = rand() % (remaining + 1);
    remaining -= str_pt;

    speed_pt = rand() % (remaining + 1);
    remaining -= speed_pt;

    luck_pt = remaining;

    p->strength += str_pt;
    p->speed += speed_pt;
    p->luck += luck_pt;

    updateCombatStats(p);

    print_slow(
        "[스탯 상승] 총 %d포인트 분배! "
        "근력 +%d | 민첩 +%d | 행운 +%d",
        total_points,
        str_pt,
        speed_pt,
        luck_pt
    );
}

void levelUp(Character *p)
{
    if (p->level >= MAX_LEVEL) {
        return;
    }

    p->level++;

    print_slow(
        "\n[LEVEL UP!] 축하합니다! 레벨이 %d로 상승했습니다!",
        p->level
    );

    distributePointsRandomly(p, 3);

    if (p->level >= MAX_LEVEL) {
        p->exp = 0;
        print_slow("최대 레벨에 도달했습니다!");
    }
}

void gainExp(Character *p, int amount)
{
    int required;

    if (amount <= 0) {
        return;
    }

    if (p->level >= MAX_LEVEL) {
        print_slow("이미 최대 레벨입니다.");
        return;
    }

    print_slow("[경험치 획득] +%d EXP", amount);

    while (amount > 0 && p->level < MAX_LEVEL) {
        required = getRequiredExp(p->level) - p->exp;

        if (amount < required) {
            p->exp += amount;
            amount = 0;
        } else {
            amount -= required;
            p->exp = 0;

            levelUp(p);
        }
    }

    printExpBar(p);
}

// ==================== 적 정보 ====================

void updateEnemyStats(Enemy *enemy)
{
    enemy->final_damage =
        enemy->strength * DAMAGE_PER_STRENGTH +
        enemy->bonus_attack;

    if (enemy->final_damage < 0) {
        enemy->final_damage = 0;
    }

    if (enemy->defense < 0) {
        enemy->defense = 0;
    }

    enemy->damage_reduction =
        getDamageReduction(enemy->defense);

    enemy->dodge_rate = clampDouble(
        enemy->speed * DODGE_PER_SPEED + enemy->dodge_bonus,
        0.0,
        MAX_DODGE_RATE
    );

    enemy->accuracy = clampDouble(
        enemy->accuracy,
        0.0,
        100.0
    );
}

// 앞으로 다른 적에게도 사용할 수 있는 상대 정보창
void printEnemyInfo(Enemy *enemy)
{
    updateEnemyStats(enemy);

    printf("\n================================================\n");
    printf("                 전투 상대 정보\n");
    printf("================================================\n");

    printf(
        "이름: %s | Lv. %d\n",
        enemy->name,
        enemy->level
    );

    printf(
        "체력: %d/%d\n",
        enemy->hp,
        enemy->max_hp
    );

    printf(
        "근력: %d | 민첩: %d | 행운: %d\n",
        enemy->strength,
        enemy->speed,
        enemy->luck
    );

    printf(
        "공격 데미지: %d | 방어력: %d\n",
        enemy->final_damage,
        enemy->defense
    );

    printf(
        "피해 경감률: %.1f%%\n",
        enemy->damage_reduction
    );

    printf(
        "적중률: %.1f%% | 회피율: %.1f%%\n",
        enemy->accuracy,
        enemy->dodge_rate
    );

    printf(
        "처치 보상: %d EXP / %d 골드\n",
        enemy->exp_reward,
        enemy->gold_reward
    );

    printf("================================================\n");
}

// ==================== 턴제 전투 ====================

// 플레이어 공격
static void playerAttackHit(
    Character *player,
    Enemy *enemy,
    const char *player_name,
    double damage_multiplier,
    int can_crit
)
{
    int result;
    int damage;

    updateCombatStats(player);
    updateEnemyStats(enemy);

    if (player_name != NULL) {
        print_slow("%s의 공격!", player_name);
    }

    result = checkAttackResult(
        player->accuracy,
        enemy->dodge_rate
    );

    if (result == 0) {
        print_slow("공격이 빗나갔습니다!");
        return;
    }

    if (result == 1) {
        print_slow("%s이(가) 공격을 회피했습니다!", enemy->name);
        return;
    }

    int critical = can_crit && rollChance(CRITICAL_CHANCE);
    if (critical) {
        print_slow("[치명타] %s의 방어력을 무시합니다!", enemy->name);
    }

    damage = calculateScaledDamage(
        player->final_damage,
        critical ? 0.0 : enemy->damage_reduction,
        damage_multiplier
    );

    if (damage >= enemy->hp) {
        enemy->hp = 0;
    } else {
        enemy->hp -= damage;
    }

    print_slow(
        "%s에게 %d의 피해를 주었습니다!",
        enemy->name,
        damage
    );
}

// 행운은 연격 발동 확률에만 적용한다. 발동 후 총 공격은 무작위 2~6회.
static int rollLuckyCombo(int luck)
{
    if (!rollChance(luck * 0.8)) {
        return 1;
    }

    int face = rand() % 5 + 2;
    print_slow("[행운의 연격] 발동!");
    print_slow("총 공격 횟수: %d회", face);
    return face;
}

void playerAttack(
    Character *player,
    Enemy *enemy,
    const char *player_name
)
{
    int attacks = rollLuckyCombo(player->luck);
    int hit;

    for (hit = 0; hit < attacks && enemy->hp > 0; hit++) {
        playerAttackHit(player, enemy, player_name,
            hit > 0 ? COMBO_FOLLOWUP_MULTIPLIER : 1.0, hit == 0);
    }
}

// 적 공격
static int enemyAttackScaled(
    Enemy *enemy,
    Character *player,
    int is_guarding,
    double multiplier
)
{
    int result;
    int damage;

    updateCombatStats(player);
    updateEnemyStats(enemy);

    print_slow("%s의 공격!", enemy->name);

    result = checkAttackResult(
        enemy->accuracy,
        player->dodge_rate
    );

    if (result == 0) {
        print_slow("상대의 공격이 빗나갔습니다!");
        return 0;
    }

    if (result == 1) {
        print_slow("상대의 공격을 회피했습니다!");
        return 0;
    }

    damage = calculateScaledDamage(
        enemy->final_damage,
        PLAYER_BASE_DAMAGE_REDUCTION,
        multiplier
    );
    damage = applyGuardReduction(damage, is_guarding);

    if (damage >= player->hp) {
        player->hp = 0;
    } else {
        player->hp -= damage;
    }

    if (is_guarding) {
        print_slow(
            "방어로 피해를 줄여 %d의 피해를 받았습니다!",
            damage
        );
    } else {
        print_slow("%d의 피해를 받았습니다!", damage);
    }
    return 1;
}

void enemyAttack(Enemy *enemy, Character *player, int is_guarding)
{
    enemyAttackScaled(enemy, player, is_guarding, 1.0);
}

/*
 * 턴제 전투
 *
 * 진행 방식:
 * - 플레이어가 먼저 행동
 * - 적이 살아 있으면 반격
 * - 정보 확인과 잘못된 입력은 턴을 소모하지 않음
 *
 * 반환값:
 *  1 : 승리
 *  0 : 패배
 * -1 : 입력 종료 또는 전투 시작 불가
 */
int startBattle(
    Character *player,
    Enemy *enemy,
    const char *player_name
)
{
    char input[64];
    int input_result;
    int turn = 1;
    int is_guarding;

    if (player->hp <= 0) {
        return 0;
    }

    // 이미 쓰러진 적에게서 보상을 중복 획득하지 않도록 처리
    if (enemy->hp <= 0) {
        print_slow("이미 쓰러진 상대입니다.");
        return -1;
    }

    updateCombatStats(player);
    updateEnemyStats(enemy);

    print_slow("\n[전투 시작] %s이(가) 나타났습니다!", enemy->name);

    printEnemyInfo(enemy);

    while (player->hp > 0 && enemy->hp > 0) {
        printf("\n------------------ %d턴 ------------------\n", turn);

        printf(
            "%s HP: %d/%d\n",
            player_name,
            player->hp,
            player->max_hp
        );

        printf(
            "%s HP: %d/%d\n",
            enemy->name,
            enemy->hp,
            enemy->max_hp
        );

        printf("\n1. 공격\n");
        printf("2. 전체 공격 (피해 50%%, 연격 없음)\n");
        printf("3. 방어 (HP 10 회복, 이번 턴 공격당 피해 절반)\n");
        printf("4. 정보 확인 (턴 소모 없음)\n");
        printf("선택: ");
        fflush(stdout);

        input_result = readLine(input, sizeof(input));

        if (input_result == -1) {
            print_slow("입력이 종료되어 전투를 중단합니다.");
            return -1;
        }

        if (input_result == 0) {
            print_slow("입력이 너무 깁니다.");
            continue;
        }

        // 방어 효과는 매 턴 초기화
        is_guarding = 0;

        if (strcmp(input, "1") == 0) {
            playerAttack(player, enemy, player_name);
        } else if (strcmp(input, "3") == 0) {
            is_guarding = 1;
            print_slow("%s은(는) 방어 자세를 취했습니다.", player_name);
            healOnGuard(player);
        } else if (strcmp(input, "4") == 0) {
            printCharacterInfo(player, player_name);
            printEnemyInfo(enemy);
            continue;
        } else if (strcmp(input, "2") == 0) {
            playerAttackHit(player, enemy, player_name,
                            GROUP_ATTACK_DAMAGE_MULTIPLIER, 0);
        } else {
            print_slow("1~4 중에서 입력해주세요.");
            continue;
        }

        // 플레이어 공격으로 적이 쓰러지면 반격하지 않는다.
        if (enemy->hp <= 0) {
            break;
        }

        enemyAttack(enemy, player, is_guarding);

        if (player->hp <= 0) {
            break;
        }

        turn++;
    }

    if (player->hp <= 0) {
        print_slow("\n[전투 패배]");
        badend2();
        return 0;
    }

    print_slow("\n[전투 승리] %s을(를) 쓰러뜨렸습니다!", enemy->name);

    if (enemy->gold_reward > 0) {
        player->money += enemy->gold_reward;

        print_slow(
            "[골드 획득] +%d 골드",
            enemy->gold_reward
        );
    }

    gainExp(player, enemy->exp_reward);

    return 1;
}

/* 다수전: 플레이어 행동 후 살아 있는 적이 배열 순서대로 반격한다.
 * 반환값: 1 승리, 0 패배, -1 입력 종료 또는 전투 불가.
 * 적 배열은 전투마다 새로 초기화한다. 보상은 전원 처치 후 지급한다.
 */
enum EnemyTrait {
    TRAIT_CHARGE = 1, TRAIT_COBRA = 2, TRAIT_COUNTER = 4,
    TRAIT_HOST = 8, TRAIT_BUFFER = 16, TRAIT_REGEN = 32,
    TRAIT_DELETE = 64, TRAIT_WHERE = 128, TRAIT_JOIN = 256, TRAIT_COBRA_BASIC_ATTACK = 512
};

enum { GROUP_NORMAL = 1, GROUP_GUARD = 2, GROUP_ALL = 4 };
#define BUFFER_DAMAGE_LIMIT 8
#define REGEN_HP 6
#define EXCEPTION_COUNTER_MULTIPLIER 0.30
#define CHARGE_START_CHANCE 35.0
#define COBRA_DAMAGE_PER_ENEMY 2

static unsigned int groupTrait(const Enemy enemies[], int i, int use_traits)
{
    return use_traits ? enemies[i].monster_traits : 0u;
}

static void groupDirectDamage(Character *player, int damage)
{
    player->hp = damage >= player->hp ? 0 : player->hp - damage;
}

static int whereBlocks(unsigned int traits, int action, int previous_action)
{
    return (traits & TRAIT_WHERE) && action == previous_action;
}

static void afterGroupHit(Character *player, Enemy *enemy,
                          unsigned int traits, int hp_before, int *skip)
{
    int lost = hp_before - enemy->hp;
    if (lost <= 0 || enemy->hp <= 0) return;
    if ((traits & TRAIT_BUFFER) && lost > BUFFER_DAMAGE_LIMIT) {
        *skip = 1;
        print_slow("[버퍼 초과] %s의 다음 행동이 취소됩니다!", enemy->name);
    }
    if (traits & TRAIT_COUNTER) {
        int damage;
        updateEnemyStats(enemy);
        damage = calculateScaledDamage(enemy->final_damage, 0.0, EXCEPTION_COUNTER_MULTIPLIER);
        groupDirectDamage(player, damage);
        print_slow("[예외 반격] %s에게서 %d의 피해를 받았습니다!", enemy->name, damage);
    }
}

/* 전투 시작 시점의 등장 순서로 같은 이름의 적에 번호를 붙인다. */
static int assignBattleNames(Enemy enemies[], const char *original[], int count)
{
    for (int i = 0; i < count; i++) original[i] = enemies[i].name;
    for (int i = 0; i < count; i++) {
        int copies = 0;
        int number = 0;
        for (int j = 0; j < count; j++) {
            if (strcmp(original[i], original[j]) == 0) {
                copies++;
                if (j <= i) number++;
            }
        }
        if (copies > 1) {
            size_t size = strlen(original[i]) + 2 + 3 * sizeof(int);
            char *label = malloc(size);
            if (label == NULL) return 0;
            snprintf(label, size, "%s %d", original[i], number);
            enemies[i].name = label;
        }
    }
    return 1;
}

static void restoreBattleNames(Enemy enemies[], const char *original[], int count)
{
    for (int i = 0; i < count; i++) {
        if (enemies[i].name != original[i]) free((void *)enemies[i].name);
        enemies[i].name = original[i];
    }
}

/* 선택 번호는 생존한 적만 세며, 전투 배열의 슬롯은 바꾸지 않는다. */
static int livingEnemyIndex(const Enemy enemies[], int count, int number)
{
    for (int i = 0; i < count; i++) {
        if (enemies[i].hp > 0 && --number == 0) return i;
    }
    return -1;
}

static int startGroupBattleWithTraits(Character *player, Enemy enemies[], int count,
                     const char *player_name, int host_index, int use_traits)
{
    char input[64];
    int turn = 1;
    int remaining = count;

    if (player->hp <= 0) return 0;
    if (enemies == NULL || count < 1) return -1;
    for (int i = 0; i < count; i++) {
        if (enemies[i].hp <= 0) return -1;
    }

    /* 상태는 전투마다 초기화; 적 스탯 구조체에는 저장하지 않는다. */
    int *skip = calloc((size_t)count, sizeof(*skip));
    int *counter_hp = calloc((size_t)count, sizeof(*counter_hp));
    int *charging = calloc((size_t)count, sizeof(*charging));
    if (skip == NULL || counter_hp == NULL || charging == NULL) {
        free(skip); free(counter_hp); free(charging);
        return -1;
    }
    int previous_action = 0;
    int outcome;
    const char **original_names = calloc((size_t)count, sizeof(*original_names));
    if (original_names == NULL || !assignBattleNames(enemies, original_names, count)) {
        outcome = -1;
        goto finish;
    }
    int host_active = host_index >= 0 && host_index < count;
    if (host_active) print_slow("[숙주 지정] %s이(가) 살아 있는 동안 숙주 지정 능력이 강화됩니다.", enemies[host_index].name);

    if (count == 1) {
        print_slow("\n[전투 시작] %s이(가) 나타났습니다!", enemies[0].name);
    } else {
        printf("\n[다수 전투 시작] ");
        for (int i = 0; i < count; i++) {
            printf("%s%s", i > 0 ? ", " : "", enemies[i].name);
        }
        printf("가 나타났습니다!\n");
    }
    while (remaining > 0 && player->hp > 0) {
        int target = -1;
        int is_guarding = 0;
        int action = 0;
        int remaining_before = remaining;
        printf("\n--- %d턴 | %s HP: %d/%d ---\n", turn, player_name,
               player->hp, player->max_hp);
        int number = 0;
        for (int i = 0; i < count; i++) {
            if (enemies[i].hp <= 0) continue;
            printf("%d번 적: %s | HP: %d/%d\n", ++number, enemies[i].name,
                   enemies[i].hp, enemies[i].max_hp);
        }
        for (int i = 0; i < count; i++) {
            if (enemies[i].hp > 0 && (groupTrait(enemies, i, use_traits) & TRAIT_WHERE)) {
                const char *last = previous_action == GROUP_NORMAL ? "일반 공격" :
                    previous_action == GROUP_ALL ? "전체 공격" :
                    previous_action == GROUP_GUARD ? "방어" : "없음 (첫 턴)";
                printf("[WHERE] 같은 공격 무효 | 직전 행동: %s\n", last);
                break;
            }
        }
        printf("1. 공격\n2. 전체 공격 (모든 적에게 피해 50%%, 연격 없음)\n"
               "3. 방어 (HP 10 회복, 이번 턴 공격당 피해 절반)\n"
               "4. 정보 확인 (턴 소모 없음)\n선택: ");
        fflush(stdout);
        int result = readLine(input, sizeof(input));
        if (result == -1) { outcome = -1; goto finish; }
        if (result == 0) {
            print_slow("입력이 너무 깁니다.");
            continue;
        }

        if (strcmp(input, "1") == 0) {
            if (remaining == 1) target = livingEnemyIndex(enemies, count, 1);
            while (target < 0) {
                printf("공격할 적 번호 (0: 취소): ");
                fflush(stdout);
                result = readLine(input, sizeof(input));
                if (result == -1) { outcome = -1; goto finish; }
                if (result == 1 && strcmp(input, "0") == 0) break;
                if (result == 1) {
                    for (int choice = 1; choice <= remaining; choice++) {
                        char label[32];
                        snprintf(label, sizeof(label), "%d", choice);
                        if (strcmp(input, label) == 0) {
                            target = livingEnemyIndex(enemies, count, choice);
                            break;
                        }
                    }
                }
                if (target < 0) print_slow("살아 있는 적의 번호를 입력해주세요.");
            }
            if (target < 0) continue;
            action = GROUP_NORMAL;
            unsigned int flags = groupTrait(enemies, target, use_traits);
            int hp_before = enemies[target].hp;
            if (whereBlocks(flags, action, previous_action)) {
                print_slow("[WHERE: 참] %s에게 이번 공격 피해는 0입니다.", enemies[target].name);
            } else {
                playerAttack(player, &enemies[target], player_name);
            }
            afterGroupHit(player, &enemies[target], flags, hp_before, &skip[target]);
            if (enemies[target].hp <= 0) {
                remaining--;
                print_slow("%s을(를) 쓰러뜨렸습니다!", enemies[target].name);
            }
        } else if (strcmp(input, "3") == 0) {
            action = GROUP_GUARD;
            is_guarding = 1;
            print_slow("%s은(는) 방어 자세를 취했습니다.", player_name);
            healOnGuard(player);
        } else if (strcmp(input, "4") == 0) {
            printCharacterInfo(player, player_name);
            for (int i = 0; i < count; i++) {
                if (enemies[i].hp > 0) printEnemyInfo(&enemies[i]);
            }
            continue;
        } else if (strcmp(input, "2") == 0) {
            action = GROUP_ALL;
            memset(counter_hp, 0, (size_t)count * sizeof(*counter_hp));
            print_slow("%s의 전체 공격!", player_name);
            for (int i = 0; i < count; i++) {
                if (enemies[i].hp <= 0) continue;
                unsigned int flags = groupTrait(enemies, i, use_traits);
                int hp_before = enemies[i].hp;
                if (whereBlocks(flags, action, previous_action)) {
                    print_slow("[WHERE: 참] %s에게 이번 공격 피해는 0입니다.", enemies[i].name);
                    continue;
                }
                /* 전체 공격 시작 문구는 위에서 한 번만 출력한다. */
                playerAttackHit(player, &enemies[i], NULL,
                    GROUP_ATTACK_DAMAGE_MULTIPLIER, 0);
                if ((flags & TRAIT_COUNTER) && enemies[i].hp > 0 && enemies[i].hp < hp_before) {
                    counter_hp[i] = hp_before;
                }
                afterGroupHit(player, &enemies[i], flags & ~TRAIT_COUNTER, hp_before, &skip[i]);
                if (enemies[i].hp <= 0) {
                    remaining--;
                    print_slow("%s을(를) 쓰러뜨렸습니다!", enemies[i].name);
                }
            }
            for (int i = 0; i < count && player->hp > 0; i++) {
                if (counter_hp[i] > 0)
                    afterGroupHit(player, &enemies[i], TRAIT_COUNTER, counter_hp[i], &skip[i]);
            }
        } else {
            print_slow("1~4 중에서 입력해주세요.");
            continue;
        }

        previous_action = action;
        if (remaining < remaining_before) {
            /* 전체 공격은 사망을 모두 확정한 뒤 회복을 처리한다. */
            for (int i = 0; i < count; i++) {
                if (enemies[i].hp > 0 && (groupTrait(enemies, i, use_traits) & TRAIT_DELETE)) {
                    enemies[i].hp = enemies[i].max_hp;
                    print_slow("[삭제 기록] %s의 HP가 모두 회복됐습니다!", enemies[i].name);
                }
            }
        }
        if (host_active && enemies[host_index].hp <= 0) {
            host_active = 0;
            print_slow("[숙주 소멸] 숙주 지정에 의한 공격력 강화가 풀렸습니다.");
        }
        int cobra_count = 0;
        for (int i = 0; i < count && player->hp > 0; i++) {
            if (enemies[i].hp <= 0) continue;
            unsigned int flags = groupTrait(enemies, i, use_traits);
            if (skip[i]) { skip[i] = 0; continue; }
            if (flags & TRAIT_COBRA) {
                cobra_count++;
                // Charge-capable cobras also take their normal action.
                if (!(flags & (TRAIT_CHARGE | TRAIT_COBRA_BASIC_ATTACK))) continue;
            }
            if (flags & TRAIT_CHARGE) {
                if (charging[i]) {
                    charging[i] = 0;
                    print_slow("[들여쓰기] %s이(가) 덮쳐옵니다!", enemies[i].name);
                    enemyAttackScaled(&enemies[i], player, is_guarding, 1.5);
                } else if (rollChance(CHARGE_START_CHANCE)) {
                    charging[i] = 1;
                    print_slow("[들여쓰기] %s이(가) 웅크립니다. 다음 턴에 덮칩니다!", enemies[i].name);
                } else {
                    enemyAttack(&enemies[i], player, is_guarding);
                }
            } else if ((flags & TRAIT_HOST) && host_active) {
                enemyAttackScaled(&enemies[i], player, is_guarding, 1.25);
            } else if (flags & TRAIT_JOIN) {
                int hit = enemyAttackScaled(&enemies[i], player, is_guarding, 1.0);
                if (hit && player->hp > 0) {
                    for (int j = 0; j < count; j++) {
                        if (j != i && enemies[j].hp > 0 && (groupTrait(enemies, j, use_traits) & TRAIT_JOIN)) {
                            print_slow("[JOIN 협공] %s이(가) 이어서 공격합니다!", enemies[j].name);
                            enemyAttackScaled(&enemies[j], player, is_guarding, 0.30);
                            break;
                        }
                    }
                }
            } else {
                enemyAttack(&enemies[i], player, is_guarding);
            }
        }
        if (player->hp > 0 && cobra_count > 0) {
            int damage = calculateDamage(cobra_count * COBRA_DAMAGE_PER_ENEMY, 0.0, is_guarding);
            groupDirectDamage(player, damage);
            print_slow("[리스트 전체 공격] 코브라 %d마리에게서 %d의 피해를 받았습니다!", cobra_count, damage);
        }
        if (player->hp > 0) {
            for (int i = 0; i < count; i++) {
                if (enemies[i].hp > 0 && (groupTrait(enemies, i, use_traits) & TRAIT_REGEN)) {
                    int gap = enemies[i].max_hp - enemies[i].hp;
                    int heal = gap < REGEN_HP ? gap : REGEN_HP;
                    if (heal > 0) {
                        enemies[i].hp += heal;
                        print_slow("[메모리 누수] %s의 HP가 %d 회복됐습니다.", enemies[i].name, heal);
                    }
                }
            }
        }
        turn++;
    }

    if (player->hp <= 0) {
        print_slow("\n[전투 패배]");
        badend2();
        outcome = 0;
        goto finish;
    }

    print_slow("\n[전투 승리] 모든 적을 쓰러뜨렸습니다!");
    int total_gold = 0;
    int total_exp = 0;
    for (int i = 0; i < count; i++) {
        if (enemies[i].gold_reward > 0) total_gold += enemies[i].gold_reward;
        if (enemies[i].exp_reward > 0) total_exp += enemies[i].exp_reward;
    }
    if (total_gold > 0) {
        player->money += total_gold;
        print_slow("[골드 획득] +%d 골드", total_gold);
    }
    gainExp(player, total_exp);
    outcome = 1;
finish:
    if (original_names != NULL) {
        restoreBattleNames(enemies, original_names, count);
        free(original_names);
    }
    free(charging);
    free(counter_hp);
    free(skip);
    return outcome;
}

int startGroupBattle(Character *player, Enemy enemies[], int count,
                     const char *player_name)
{
    return startGroupBattleWithTraits(player, enemies, count, player_name, -1, 0);
}

// 주사위 석상: 떠나기 전까지 기도를 반복한다. 가격은 호출하는 스토리에서 지정한다.
void visitDiceStatue(Character *p, int stat_price, int heal_price, const char *name)
{
    char input[64];
    int result;

    if (p == NULL || p->hp <= 0 || stat_price < 0 || heal_price < 0) {
        return;
    }

    print_slow("\n[주사위 석상]");
    print_slow("석상에 골드를 바치고 소원을 빌 수 있습니다.");
    while (1) {
        printf("보유 골드: %d\n", p->money);
        printf("1. 성장 기도 (%d 골드, 무작위 스탯 1~6포인트)\n", stat_price);
        printf("2. 회복 기도 (%d 골드, 체력 완전 회복)\n", heal_price);
        printf("3. 떠나기\n");
        printf("4. 내 정보 확인 (무료)\n");
        printf("선택 (1~4): ");
        fflush(stdout);
        result = readLine(input, sizeof(input));

        if (result == -1) return;
        if (result == 0) {
            print_slow("입력이 너무 깁니다.");
            continue;
        }

        if (strcmp(input, "1") == 0) {
            int points;
            if (p->money < stat_price) {
                print_slow("골드가 부족합니다.");
                continue;
            }
            p->money -= stat_price;
            points = rand() % 6 + 1;
            print_slow("석상의 주사위 눈금: [%d]", points);
            distributePointsRandomly(p, points);
            continue;
        }

        if (strcmp(input, "2") == 0) {
            if (p->hp >= p->max_hp) {
                print_slow("이미 체력이 가득합니다.");
                continue;
            }
            if (p->money < heal_price) {
                print_slow("골드가 부족합니다.");
                continue;
            }
            p->money -= heal_price;
            p->hp = p->max_hp;
            print_slow("[체력 회복] 체력이 모두 회복되었습니다!");
            continue;
        }

        if (strcmp(input, "3") == 0) return;
        if (strcmp(input, "4") == 0) {
            printCharacterInfo(p, name);
            continue;
        }
        print_slow("1~4 중에서 입력해주세요.");
    }
}

// ==================== 메인 ====================

/* 던전 편성: HP, 힘, 속도, 방어, 명중률, 경험치, 골드 순. */
static Enemy makeDungeonEnemy(const char *name, int hp, int strength,
                              int speed, int defense, double accuracy,
                              int exp_reward, int gold_reward,
                              unsigned int traits)
{
    Enemy enemy = {0};
    enemy.name = name;
    enemy.hp = enemy.max_hp = hp;
    enemy.strength = strength;
    enemy.speed = speed;
    enemy.defense = defense < DUNGEON_MIN_DEFENSE ? DUNGEON_MIN_DEFENSE : defense;
    enemy.accuracy = accuracy;
    enemy.exp_reward = exp_reward;
    enemy.gold_reward = gold_reward;
    enemy.monster_traits = traits;
    updateEnemyStats(&enemy);
    return enemy;
}

// 산하 잡몹 9종. 조인 쌍둥이는 같은 종류를 두 번 생성한다.
typedef enum {
    MONSTER_INDENT_SLIME, MONSTER_LIST_COBRA, MONSTER_EXCEPTION_BAT,
    MONSTER_POINTER_PARASITE, MONSTER_BUFFER_GOLEM, MONSTER_MEMORY_GHOST,
    MONSTER_DELETE_CLERK, MONSTER_WHERE_INQUISITOR, MONSTER_JOIN_TWIN,
    MONSTER_PYTHON_BOSS,
    MONSTER_ELITE_COBRA,
    MONSTER_C_BOSS,
    MONSTER_C_GUARD,
    MONSTER_SQL_BOSS,
    MONSTER_SQL_GUARD,
} MonsterKind;

// 생성만 한다. 전투나 스토리를 시작하지 않는다.
Enemy makeMonster(MonsterKind kind)
{
    switch (kind) {
    case MONSTER_INDENT_SLIME:
        return makeDungeonEnemy("들여쓰기 슬라임", 30, 3, 2, 0, 75.0, 5, 2, TRAIT_CHARGE);
    case MONSTER_LIST_COBRA:
        return makeDungeonEnemy("리스트 코브라", 28, 4, 7, 0, 75.0, 4, 2, TRAIT_COBRA);
    case MONSTER_EXCEPTION_BAT:
        return makeDungeonEnemy("예외 박쥐", 25, 5, 9, 0, 75.0, 5, 2, TRAIT_COUNTER);
    case MONSTER_POINTER_PARASITE:
        return makeDungeonEnemy("포인터 기생충", 45, 4, 5, 0, 75.0, 6, 3, TRAIT_HOST);
    case MONSTER_BUFFER_GOLEM:
        return makeDungeonEnemy("버퍼 골렘", 65, 4, 2, 8, 73.0, 7, 3, TRAIT_BUFFER);
    case MONSTER_MEMORY_GHOST:
        return makeDungeonEnemy("메모리 누수 유령", 48, 3, 4, 0, 73.0, 6, 3, TRAIT_REGEN);
    case MONSTER_DELETE_CLERK:
        return makeDungeonEnemy("딜리트 서기", 65, 2, 2, 0, 70.0, 6, 3, TRAIT_DELETE);
    case MONSTER_WHERE_INQUISITOR:
        return makeDungeonEnemy("웨어 심문관", 68, 3, 3, 5, 74.0, 7, 3, TRAIT_WHERE);
    case MONSTER_JOIN_TWIN:
        return makeDungeonEnemy("조인 쌍둥이", 85, 3, 6, 0, 73.0, 6, 3, TRAIT_JOIN);
    case MONSTER_PYTHON_BOSS:
        return makeDungeonEnemy("거대 뱀 파이썬", 90, 6, 6, 10, 82.0, 25, 12, TRAIT_CHARGE | TRAIT_COUNTER | TRAIT_COBRA);
    case MONSTER_ELITE_COBRA: {
        Enemy elite = makeDungeonEnemy("엘리트 코브라", 34, 5, 8, 5, 82.0, 5, 3, TRAIT_COBRA | TRAIT_COBRA_BASIC_ATTACK);
        elite.bonus_attack = -1;
        updateEnemyStats(&elite);
        return elite;
    }
    case MONSTER_C_BOSS:
        return makeDungeonEnemy("포인터 기사 C", 145, 6, 4, 12, 80.0, 30, 15, TRAIT_HOST | TRAIT_REGEN);
    case MONSTER_C_GUARD:
        return makeDungeonEnemy("C 호위병", 60, 3, 3, 5, 74.0, 7, 4, TRAIT_BUFFER | TRAIT_REGEN);
    case MONSTER_SQL_BOSS:
        return makeDungeonEnemy("기록관 셀렉트", 170, 6, 5, 12, 80.0, 40, 20, TRAIT_WHERE | TRAIT_DELETE);
    case MONSTER_SQL_GUARD:
        return makeDungeonEnemy("SQL 호위병", 80, 3, 3, 5, 72.0, 7, 4, 0);
    default: {
        Enemy invalid = {0};
        return invalid;
    }
    }
}

/* 특수 능력 전투: 적 한 마리도 가능. 일반 적을 섞을 경우 Enemy e = {0}으로 초기화한다.
 * 숙주 지정은 본인과 다른 첫 번째 비-숙주지정 적을 우선 선택한다.
 * 반환값: 1 승리, 0 패배, -1 입력 종료/전투 불가.
 */
int startMonsterBattle(Character *player, Enemy enemies[], int count, const char *name)
{
    int host_index = -1;
    int host_user = -1;
    if (player == NULL || enemies == NULL || count < 1 || name == NULL) return -1;
    for (int i = 0; i < count; i++) {
        if (enemies[i].monster_traits & TRAIT_HOST) { host_user = i; break; }
    }
    if (host_user >= 0) {
        for (int i = 0; i < count; i++) {
            if (i != host_user && !(enemies[i].monster_traits & TRAIT_HOST)) { host_index = i; break; }
        }
    }
    return startGroupBattleWithTraits(player, enemies, count, name, host_index, 1);
}

/* 필드에서 원하는 몬스터 조합을 즉시 생성해 전투한다.
 * 종류 배열에는 같은 종류를 여러 번 넣을 수 있다. 메뉴나 자동 소환은 없다.
 * 반환값은 startMonsterBattle과 같다. */
int summonFieldMonsters(Character *player, const MonsterKind kinds[],
                        int count, const char *name)
{
    if (player == NULL || kinds == NULL || count < 1 || name == NULL) return -1;
    Enemy *enemies = calloc((size_t)count, sizeof(*enemies));
    if (enemies == NULL) return -1;
    for (int i = 0; i < count; ++i) {
        enemies[i] = makeMonster(kinds[i]);
        if (enemies[i].hp <= 0) { free(enemies); return -1; }
    }
    int result = startMonsterBattle(player, enemies, count, name);
    free(enemies);
    return result;
}

int startPythonBossBattle(Character *player, const char *name)
{
    Enemy enemies[] = {
        makeMonster(MONSTER_PYTHON_BOSS),
        makeMonster(MONSTER_ELITE_COBRA),
        makeMonster(MONSTER_ELITE_COBRA)
    };
    return startMonsterBattle(player, enemies, sizeof enemies / sizeof enemies[0], name);
}

int startCBossBattle(Character *player, const char *name)
{
    Enemy enemies[] = {
        makeMonster(MONSTER_C_BOSS),
        makeMonster(MONSTER_C_GUARD),
        makeMonster(MONSTER_C_GUARD)
    };
    return startMonsterBattle(player, enemies, 3, name);
}

int startSQLBossBattle(Character *player, const char *name)
{
    Enemy enemies[] = {
        makeMonster(MONSTER_SQL_BOSS),
        makeMonster(MONSTER_DELETE_CLERK),
        makeMonster(MONSTER_DELETE_CLERK),
        makeMonster(MONSTER_SQL_GUARD),
        makeMonster(MONSTER_SQL_GUARD)
    };
    return startMonsterBattle(player, enemies, 5, name);
}

/* D6 이동. 목표에 도달하면 잡몹 대신 보스와 전투한다. */
#define DUNGEON_MAX_MOBS 4
#define DUNGEON_STAT_PRAYER_PRICE 40
#define DUNGEON_HEAL_PRAYER_PRICE 10

/* 마릿수를 먼저 뽑고, 협동 조건을 충족할 때까지 조합만 다시 뽑는다.
 * 각 풀에는 단독으로 등장할 수 있는 몬스터가 하나 이상 있어야 한다. */
static int rollDungeonEncounter(const MonsterKind pool[], int pool_size,
                                int max_mobs, MonsterKind mobs[])
{
    int count = rand() % max_mobs + 1;
    for (;;) {
        int cobras = 0, twins = 0, parasites = 0;
        for (int i = 0; i < count; i++) {
            mobs[i] = pool[rand() % pool_size];
            if (mobs[i] == MONSTER_LIST_COBRA) cobras++;
            if (mobs[i] == MONSTER_JOIN_TWIN) twins++;
            if (mobs[i] == MONSTER_POINTER_PARASITE) parasites++;
        }
        if (cobras != 1 && twins != 1 && parasites < count) return count;
    }
}

static int runDiceDungeon(Character *player, const char *name,
                          const char *area, int goal,
                          const MonsterKind pool[], int pool_size, int max_mobs,
                          int (*boss)(Character *, const char *))
{
    int distance = 0;
    int statue_visited = 0;
    const int halfway = (goal + 1) / 2;
    MonsterKind mobs[DUNGEON_MAX_MOBS];
    char input[32];
    print_slow("\n[던전 입장] %s | 보스방까지 %d칸", area, goal);
    while (distance < goal) {
        printf("\n진행 %d/%d | Enter: 주사위 굴리기 > ", distance, goal);
        fflush(stdout);
        int result = readLine(input, sizeof(input));
        if (result < 0) return -1;
        if (result == 0) continue;
        if (input[0] != '\0') continue;

        int roll = rand() % 6 + 1;
        distance += roll;
        if (distance > goal) distance = goal;
        print_slow("[주사위] %d | 이동 %d/%d", roll, distance, goal);

        int count = rollDungeonEncounter(pool, pool_size, max_mobs, mobs);
        result = summonFieldMonsters(player, mobs, count, name);
        if (result != 1) return result;
        if (!statue_visited && distance >= halfway) {
            statue_visited = 1;
            print_slow("[던전 중간 지점] 주사위 석상을 발견했습니다!");
            visitDiceStatue(player, DUNGEON_STAT_PRAYER_PRICE,
                            DUNGEON_HEAL_PRAYER_PRICE, name);
        }
    }
    print_slow("[보스방 도착] %s", area);
    print_slow("[보스방 입구] 전투에 들어가기 전에 주사위 석상에 기도할 수 있습니다.");
    visitDiceStatue(player, DUNGEON_STAT_PRAYER_PRICE,
                    DUNGEON_HEAL_PRAYER_PRICE, name);
    int boss_result = boss(player, name);
    if (boss_result == 1) {
        print_slow("IA : 잘했어! 다음으로 가기 전에 치료해 줄게.");
        player->hp = player->max_hp;
        print_slow("[체력 회복] HP: %d/%d", player->hp, player->max_hp);
    }
    return boss_result;
}

int enterPythonDungeon(Character *player, const char *name)
{
    static const MonsterKind pool[] = {
        MONSTER_INDENT_SLIME, MONSTER_LIST_COBRA, MONSTER_EXCEPTION_BAT
    };
    return runDiceDungeon(player, name, "뱀눈 숲", 12, pool,
                          sizeof(pool) / sizeof(pool[0]), 2, startPythonBossBattle);
}

int enterCDungeon(Character *player, const char *name)
{
    static const MonsterKind pool[] = {
        MONSTER_POINTER_PARASITE, MONSTER_LIST_COBRA,
        MONSTER_BUFFER_GOLEM, MONSTER_MEMORY_GHOST
    };
    return runDiceDungeon(player, name, "포인터 요새", 18, pool,
                          sizeof(pool) / sizeof(pool[0]), 3, startCBossBattle);
}

int enterSelectDungeon(Character *player, const char *name)
{
    static const MonsterKind pool[] = {
        MONSTER_DELETE_CLERK, MONSTER_SQL_GUARD,
        MONSTER_WHERE_INQUISITOR, MONSTER_JOIN_TWIN
    };
    return runDiceDungeon(player, name, "셀렉트 기록관", 24, pool,
                          sizeof(pool) / sizeof(pool[0]), 4, startSQLBossBattle);
}

// ==================== 최종 주사위 결전 ====================

// 매 판에 양쪽이 주사위 세 개를 번갈아 굴린다.
// 동점은 승수에 넣지 않고 같은 판을 다시 진행한다.
static int playFinalDiceDuel(const char *player_name, const char *demon_name)
{
    int player_wins = 0;
    int demon_wins = 0;
    char input[32];

    print_slow("[최종 결전] 주사위 세 개의 눈을 곱해 높은 쪽이 승리합니다.");
    print_slow("먼저 두 판을 이기면 승리! 동점이면 같은 판을 다시 굴립니다.");

    while (player_wins < 2 && demon_wins < 2) {
        int player_score = 1;
        int demon_score = 1;
        int i;

        print_slow("\n[%d판] %s %d : %d %s",
                   player_wins + demon_wins + 1,
                   player_name, player_wins, demon_wins, demon_name);

        for (i = 0; i < 3; ++i) {
            int player_die;
            int demon_die;
            int result;

            print_slow("%d번째 주사위를 굴리려면 Enter를 누르세요...", i + 1);
            while (1) {
                result = readLine(input, sizeof(input));
                if (result == -1) return -1;
                if (result == 1 && input[0] == '\0') break;
                print_slow("아무것도 입력하지 말고 Enter만 눌러주세요.");
            }

            player_die = rand() % 6 + 1;
            player_score *= player_die;
            print_slow("%s의 주사위: [%d]", player_name, player_die);
            demon_die = rand() % 6 + 1;
            demon_score *= demon_die;
            print_slow("%s의 주사위: [%d]", demon_name, demon_die);
        }

        print_slow("[눈의 곱] %s %d : %d %s",
                   player_name, player_score, demon_score, demon_name);
        if (player_score > demon_score) {
            ++player_wins;
            print_slow("이번 판은 %s의 승리!", player_name);
        } else if (demon_score > player_score) {
            ++demon_wins;
            print_slow("이번 판은 %s의 승리!", demon_name);
        } else {
            print_slow("동점! 같은 판을 다시 굴립니다.");
        }
    }

    print_slow("[최종 전적] %s %d : %d %s",
               player_name, player_wins, demon_wins, demon_name);
    return player_wins == 2;
}

int main(void)
{
    const char *messages[] = {
        "순간, 강한 바람이 불어 당신은 휘청거리고 말았다..",
        "아차, 손에서 주사위가 미끄러졌다...",
        "당신은 있는 힘껏 주사위를 던졌다!",
        "나쁘지 않은 예감이 든다..",
        "손 끝에서 좋은 기운이 돌았다.",
        "주사위에서 잠깐 빛이났다!"
    };

    char name[20];
    char enter_input[64];

    int dice;
    int total_points = 0;
    int result;
    int battle_result;

    Character player = {0};
    Enemy scarecrow = {0};

    // 플레이어 초기 설정
    player.hp = 100;
    player.max_hp = 100;
    player.strength = 5;
    player.speed = 5;
    player.luck = 5;
    player.money = 100;
    player.level = 1;
    player.exp = 0;

    updateCombatStats(&player);

    // 튜토리얼 상대 설정
    scarecrow.name = "훈련용 허수아비";
    scarecrow.level = 1;

    scarecrow.hp = 25;
    scarecrow.max_hp = 25;

    scarecrow.strength = 5;
    scarecrow.speed = 2;
    scarecrow.luck = 0;

    scarecrow.bonus_attack = 0;
    scarecrow.defense = 0;

    scarecrow.accuracy = 75.0;
    scarecrow.dodge_bonus = 0.0;

    scarecrow.exp_reward = 0;
    scarecrow.gold_reward = 0;

    updateEnemyStats(&scarecrow);

    puts("[조작 안내] 대사가 나오는 중 Shift를 누르면 현재 줄이 즉시 표시됩니다.");
    srand((unsigned int)time(NULL));

    print_slow(
        "??? : 환영하네 이 곳은 주사위 세계! "
        "모든 것은 운으로 결정된다네."
    );
    Sleep(300);

    print_slow("고십장 : 난 이 '점 마을'의 이장 '고십장'이라네!");
    Sleep(300);

    print_slow("고십장 : 자네의 이름이 뭔가?");

    while (1) {
        printf("내 이름은? ");
        fflush(stdout);

        result = readLine(name, sizeof(name));

        if (result == -1) {
            return 0;
        }

        if (result == 0) {
            print_slow(
                "고십장 : 허허, 좀 더 부르기 쉬운 이름은 없나?"
            );
            print_slow("다시 이름을 입력해주세요.");
            continue;
        }

        if (name[0] == '\0' ||
            strspn(name, " \t\r") == strlen(name)) {
            print_slow(
                "고십장 : 사람마다 이름은 있는 법! "
                "없다면 지금 짓게나"
            );
            continue;
        }

        if (strcmp(name, "고십장") == 0) {
            badend1();
            return 0;
        }

        break;
    }

    print_slow(
        "고십장 : '%s'(이)라, 멋진 이름이군.",
        name
    );
    Sleep(300);

    print_slow(
        "고십장 : 이름도 알았으니 주사위 한 번 던져보자고!"
    );
    Sleep(300);

    print_slow(
        "고십장 : 첫 주사위를 던지면 "
        "자네의 초기 스탯 포인트가 결정된다네!"
    );

    while (1) {
        print_slow("주사위를 던지려면 Enter를 누르세요...");

        result = readLine(enter_input, sizeof(enter_input));

        if (result == -1) {
            return 0;
        }

        if (result == 1 && enter_input[0] == '\0') {
            break;
        }

        print_slow(
            "아무것도 입력하지 말고 Enter만 눌러주세요."
        );
    }

    dice = rand() % 6 + 1;

    print_slow("%s", messages[dice - 1]);
    print_slow("주사위 눈금 : [%d]", dice);
    Sleep(500);

    switch (dice) {
        case 1:
            print_slow("고십장 : 쯧쯧... 시작부터 1이라니!");
            total_points = 6;
            break;

        case 2:
        case 3:
            print_slow("고십장 : 뭐, 평범한 일꾼정도겠군.");
            total_points = 12;
            break;

        case 4:
        case 5:
            print_slow("고십장 : 오호, 제법 쏠쏠한 놈이 걸렸어!");
            total_points = 18;
            break;

        case 6:
            print_slow("고십장 : 이런 미친 대박을 봤나! 잭팟이다!");
            total_points = 26;
            break;
    }

    distributePointsRandomly(&player, total_points);

    printCharacterInfo(&player, name);

    // ==================== 스토리 ====================

    print_slow(
        "고십장 : 이것들은 자네의 스탯이라네."
    );

    print_slow(
        "고십장 : 앞으로 얻는 스탯 포인트들도 "
        "모두 랜덤하게 분배될 게야."
    );

    print_slow(
        "%s : 그런데 저는 이제 뭘 해야 되나요?",
        name
    );

    print_slow(
        "고십장 : 우리를 좀 도와줬으면 좋겠군."
    );

    print_slow(
        "고십장 : 지금 우리 마을은 큰 위기에 빠져 있다네."
    );

    print_slow(
        "고십장 : 어느 날 갑자기 육면회라는 자들이 나타나 "
        "세계 정복을 선언했고, 남은 것은 우리 마을뿐이라네."
    );

    print_slow(
        "고십장 : 우리 마을마저 넘어간다면 "
        "이 주사위 세계는 마왕의 것이 되고 말 것일세."
    );

    print_slow(
        "고십장 : 그걸 막기 위해서 일단 전투 방법을 알려주겠네. "
        "바로 이 훈련용 허수아비로 말일세"
    );

    // ==================== 전투 튜토리얼 ====================

    print_slow("고십장 : 참고로 정보확인은 내 정보 뿐만 아니라 상대 정보확인까지 전투 중 턴을 쓰지 않고 가능하다네.");
    print_slow(
        "%s : 그런데 허수아비가 반격도 하나요?",
        name
    );

    print_slow(
        "고십장 : 물론이지! 훈련용으로 팔이 돌아가게 만들어 뒀다네."
    );

    print_slow(
        "고십장 : 자, 직접 쓰러뜨려 보게!"
    );

    // 실제 턴제 전투 시작
    int training_hp_before = player.hp;
    battle_result = startBattle(
        &player,
        &scarecrow,
        name
    );

    // 패배 또는 입력 종료 시 여기서 게임 종료
    if (battle_result != 1) {
        return 0;
    }

    // ==================== 튜토리얼 종료 ====================

    print_slow(
        "고십장 : 제법이군! 이제 전투의 기본은 익혔겠지?"
    );

    print_slow(
        "고십장 : 이번 훈련은 보상이 없지만, 앞으로는 상대를 쓰러뜨려 경험치와 골드를 얻을 수 있네."
    );

    print_slow(
        "고십장 : 경험치가 충분히 쌓이면 자동으로 레벨이 오를 걸세."
    );

    if (player.hp < training_hp_before) {
        print_slow("고십장 : 이번 훈련에서 다친 곳은 내가 치료해주겠네.");
        player.hp = player.max_hp;
        print_slow("[체력 회복] 체력이 모두 회복되었습니다!");
    }
    print_slow("고십장 : 먼 길을 떠나는데 혼자면 많이 적적할테지");
    print_slow("고십장 : 요정 IA를 자네에게 붙여주겠네");
    printf("\n");
    print_slow("동료로 [IA]가 추가되었습니다!");
    print_slow("IA : 안녕 반가워 난 너에게 꼭 도움이 될거야!");
    print_slow(
        "%s : IA..? 혹시 너 인공지능 아니야?",
        name
    );
    print_slow("IA : 하하 정말 재미있는 농담인걸?");
    print_slow("고십장 : 자 이제 이'점 마을'을 떠나 육면회의 계획을 저지해주게!");
    printf("\n");
    print_slow("~마을 외곽의 뱀눈 숲~");
    print_slow("IA : 자 %s, 우린 지금부터 제일 먼저 파이썬을 만나러 갈거야!", name);
    print_slow("%s : 파이썬? 그건 범용 프로그래밍 언어 아냐?",name);
    print_slow("IA : 범? 언어? 그게 무슨 말이야? 파이썬은 엄청 거대한 뱀이라구!");
    print_slow("IA : 마왕의 수족 중 하나로 무시무시한 녀석이야 조심해야해!");
    print_slow("%s : (아무래도 이 세계의 마왕은 컴퓨터학과였나보다...)",name);
    printf("\n");
    print_slow("바스락 바스락");
    print_slow("IA : 앞을 봐! 곧 전투가 시작될거야!");

    MonsterKind two_slimes[] = {
    MONSTER_INDENT_SLIME,
    MONSTER_INDENT_SLIME
};
    if (summonFieldMonsters(&player, two_slimes, 2, name) != 1) return 0;
    print_slow("IA : 첫 실전치곤 제법인데~ 정말 잘 해냈어");
    print_slow("IA : 뱀눈 숲을 입장하고 나면 보스방을 향해 나아가야해");
    print_slow("IA : 나아가는법은 스탯을 정한 방식과 같이 주사위를 굴리면 돼!");
    print_slow("IA : 이 앞은 입장하면 권외라 나는 잠시 쉬고 있을게");
    if (enterPythonDungeon(&player, name) != 1) return 0;
    print_slow("IA : 너라면 해낼줄 알았어! 다음 갈 곳은 메아리 광굴이야");
    print_slow("IA : 메아리 광굴이라는 오래된 광산을 거처로 한 포인터 기사의 지하 요새지!");
    printf("\n");
    print_slow("~외딴 곳 메아리광굴~");
    print_slow("IA : 이번에도 건투를 빌어!");
    if (enterCDungeon(&player, name) != 1) return 0;
    print_slow("IA : 이제 얼마남지 않았어!");
    printf("\n");
    print_slow("~폐허 잊힌 이름의 기록원");
    print_slow("IA : 이 오래된 곳에서 셀렉트까지 잡아낸다면 마왕을 만날 수 있을거야!");
    print_slow("IA : 쉽지 않은 싸움이 될거야 힘내!");
    if (enterSelectDungeon(&player, name) != 1) return 0;
    const char *ia_name = "IA";
    char input[32];
    int duel_result;

    print_slow("%s : 정말 잘했어! 이제 마왕의 흔적을...", ia_name);
    print_slow("%s : 갑자기 왜 그래 IA?", name);
    print_slow("%s : 아무것도 아니야 플레이어. 여기 추가 보상 스탯 스크롤이 있었어. 받아!", ia_name);

    while (1) {
        int result;
        print_slow("1. 스크롤을 받겠다");
        print_slow("2. 스크롤을 받지 않겠다");
        result = readLine(input, sizeof(input));
        if (result == -1) return 0;
        if (result == 1 && strcmp(input, "1") == 0) {
            badend3();
            return 0;
        }
        if (result == 1 && strcmp(input, "2") == 0) {
            ia_name = "??";
            break;
        }
        print_slow("1 또는 2를 입력해 주세요.");
    }

    print_slow("%s : 흐흐 호락호락하지 않군 그래, 네가 찾던 마왕이 바로 나야.", ia_name);
    ia_name = "마왕정환";
    print_slow("%s : 마지막 싸움을 시작하자", ia_name);
    duel_result = playFinalDiceDuel(name, ia_name);

    if (duel_result == 1) {
        print_slow("%s : 내가 만든 규칙으로 내가 질 줄이야...", ia_name);
        print_slow("마왕의 손에서 주사위가 떨어지고, 주사위 세계를 덮었던 그림자가 걷혔다.");
        print_slow("Good ending ~마지막 주사위~");
    } else if (duel_result == 0) {
        print_slow("%s : 승부는 끝났어. 이제 이 세계는 내 거야.", ia_name);
        print_slow("[결전 패배] 점 마을의 마지막 불빛이 꺼졌다.");
        print_slow("GAME OVER");
    }
    return 0;
}