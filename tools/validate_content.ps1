# 内容校验器（纯 PowerShell，不依赖 Python / Node）
#
#   .\tools\validate_content.ps1
#   .\tools\validate_content.ps1 -ContentRoot .\content
#
# 退出码：0 全部通过（可以有 warning），1 有 error，2 路径不对。

[CmdletBinding()]
param([string]$ContentRoot = '')

$ErrorActionPreference = 'Stop'

if (-not $ContentRoot) { $ContentRoot = Join-Path $PSScriptRoot '..\content' }
if (-not (Test-Path $ContentRoot)) {
    Write-Host "[fatal] content root not found: $ContentRoot" -ForegroundColor Red
    exit 2
}
$Root = (Resolve-Path $ContentRoot).Path

$script:Errors = 0
$script:Warns = 0

function Fail([string]$src, [string]$msg) {
    $script:Errors++
    Write-Host ("[error] {0}: {1}" -f $src, $msg) -ForegroundColor Red
}
function Warn([string]$src, [string]$msg) {
    $script:Warns++
    Write-Host ("[warn ] {0}: {1}" -f $src, $msg) -ForegroundColor Yellow
}
function Pass([string]$msg) {
    Write-Host ("[ok   ] {0}" -f $msg) -ForegroundColor Green
}

function Read-Json([string]$path, [string]$src) {
    try {
        return (Get-Content -Raw -Encoding UTF8 $path | ConvertFrom-Json)
    } catch {
        Fail $src ("JSON 解析失败: " + $_.Exception.Message)
        return $null
    }
}

function Prop($obj, [string]$name) {
    if ($null -eq $obj) { return $null }
    $p = $obj.PSObject.Properties[$name]
    if ($null -eq $p) { return $null }
    return $p.Value
}

function ArrOf($obj, [string]$name) {
    $v = Prop $obj $name
    if ($null -eq $v) { return @() }
    return @($v)
}

function Need($obj, [string]$name, [string]$src) {
    # 只看字段在不在：空数组（"skills": []）经管道回来会变成 $null，按值判断会误报
    if ($null -eq $obj -or $null -eq $obj.PSObject.Properties[$name]) {
        Fail $src ("缺少必填字段 '{0}'" -f $name)
        return $false
    }
    return $true
}

function InRange($obj, [string]$name, [double]$lo, [double]$hi, [string]$src) {
    $v = Prop $obj $name
    if ($null -eq $v) { return }
    if ([double]$v -lt $lo -or [double]$v -gt $hi) {
        Fail $src ("{0}={1} 超出范围 [{2}, {3}]" -f $name, $v, $lo, $hi)
    }
}

function CheckColor($obj, [string]$name, [string]$src) {
    $v = Prop $obj $name
    if ($null -eq $v) { return }
    if (@($v).Count -ne 4) {
        Fail $src ("{0} 必须是 4 个 0-255 的整数" -f $name)
        return
    }
    foreach ($c in $v) {
        if ([int]$c -lt 0 -or [int]$c -gt 255) {
            Fail $src ("{0} 分量 {1} 超出 0-255" -f $name, $c)
            return
        }
    }
}

# ---------------------------------------------------------------------------
$SkillKinds = @('cooldown', 'on_hit', 'on_hit_by', 'on_low_hp', 'on_wall_bounce', 'manual', 'passive')
$SkillOps = @('add_speed', 'shield', 'lifesteal', 'slow_field', 'teleport', 'resize', 'bounce_boost', 'heal', 'pierce', 'wall_gain')
$VfxTypes = @('trail', 'burst', 'ring', 'flash', 'screen_shake', 'hit_stop')
$VfxOns = @('cast', 'hit', 'expire')
# 地图随机事件（ADR-023/058）：kind 决定用哪些字段，op 复用技能那套修饰器
$HazardKinds = @('zone_damage', 'zone_slow', 'portal', 'pickup', 'launcher', 'spike',
                 'block', 'meteor', 'swap')
$HazardOps = @('add_speed', 'shield', 'lifesteal', 'slow_field', 'teleport', 'resize', 'bounce_boost', 'heal', 'pierce', 'cooldown_reset')

# 随机事件模板的字段检查：地图的 hazards 与 content/hazards/default.json 共用一套，
# 免得两处规则漂移。$checkCount 只在检查地图时限制条数（默认表不受 8 条限制）。
function CheckHazards([string]$src, $list, [bool]$checkCount) {
    if ($null -eq $list) { return }
    if ($checkCount -and @($list).Count -gt 8) {
        Fail $src ("hazards 最多 8 个，当前 " + @($list).Count)
    }
    foreach ($h in $list) {
        if ($null -eq $h) { continue }
        $kind = Prop $h 'kind'
        if ($HazardKinds -notcontains $kind) {
            Fail $src ("hazards[].kind='{0}' 不合法" -f $kind)
            continue
        }
        InRange $h 'firstAt' 0 600 $src
        InRange $h 'interval' 0 120 $src
        InRange $h 'maxAlive' 1 8 $src
        InRange $h 'warnTime' 0.1 8 $src
        InRange $h 'activeTime' 0.2 30 $src
        InRange $h 'radius' 20 600 $src
        InRange $h 'value' 0 5000 $src
        InRange $h 'factor' 0.0 1.0 $src
        InRange $h 'pairDist' 50 3000 $src
        InRange $h 'minPlayerDist' 0 1000 $src
        InRange $h 'portalGuard' 0 10 $src
        InRange $h 'angle' -360 360 $src
        InRange $h 'speed' 50 1800 $src
        InRange $h 'push' 0 1800 $src
        InRange $h 'length' 20 600 $src
        InRange $h 'width' 0 600 $src
        InRange $h 'hp' 0 100000 $src
        InRange $h 'impactScale' 0 1 $src
        InRange $h 'count' 1 40 $src
        InRange $h 'fallTime' 0.1 8 $src

        if ($kind -eq 'block') {
            if ([double](Prop $h 'hp') -le 0) {
                Fail $src "block 的 hp 必须大于 0（0 会变成永不碎裂的墙，应该用地图障碍）"
            }
            if ([double](Prop $h 'impactScale') -le 0) {
                Fail $src "block 的 impactScale 必须大于 0（否则撞不碎）"
            }
        }
        if ($kind -eq 'meteor') {
            if ([double](Prop $h 'value') -le 0) {
                Fail $src "meteor 的 value（砸中一次的伤害）必须大于 0"
            }
        }

        if ($kind -eq 'zone_damage' -and [double](Prop $h 'value') -le 0) {
            Fail $src "zone_damage 的 value（砸中一次的伤害）必须大于 0"
        }
        if ($kind -eq 'zone_slow') {
            $f = [double](Prop $h 'factor')
            if ($f -le 0 -or $f -ge 1) {
                Fail $src "zone_slow 的 factor 必须在 (0,1) 之间（0 会粘死，1 等于没减速）"
            }
        }
        if ($kind -eq 'pickup') {
            if ($HazardOps -notcontains (Prop $h 'op')) {
                Fail $src ("hazards[].op='{0}' 不合法" -f (Prop $h 'op'))
            }
            if ([double](Prop $h 'value') -lt 0) {
                Fail $src "pickup 的 value 不能是负数"
            }
            if ((Prop $h 'op') -eq 'bounce_boost' -and [double](Prop $h 'duration') -le 0) {
                Fail $src "bounce_boost 的 duration 必须大于 0（否则糖一吃就没）"
            }
        }
        if ($kind -eq 'portal') {
            $pairDist = [double](Prop $h 'pairDist')
            $radius = [double](Prop $h 'radius')
            if ($pairDist -lt $radius * 2) {
                Fail $src "portal 的 pairDist 必须 ≥ 2 倍 radius（两个门不能叠在一起）"
            }
        }
        if ($kind -eq 'launcher') {
            if ([double](Prop $h 'speed') -le 0) {
                Fail $src "launcher 的 speed 必须大于 0（不然板子弹不动）"
            }
            if ([double](Prop $h 'radius') -gt 120) {
                Fail $src "launcher 的 radius 不应超过 120（太大等于半张图都是板子）"
            }
        }
        if ($kind -eq 'spike') {
            if ([double](Prop $h 'value') -le 0) {
                Fail $src "spike 的 value（扎一次的伤害）必须大于 0"
            }
            if ([double](Prop $h 'radius') -gt 80) {
                Fail $src "spike 的 radius 不应超过 80（地刺贴墙，太大会变成整面墙都是刺）"
            }
        }
    }
}

$SkillDir = Join-Path $Root 'skills'
$CharDir = Join-Path $Root 'characters'
$MapDir = Join-Path $Root 'maps'

$SkillIds = @{}
$SkillTriggerKinds = @{}
$SkillCount = 0
$CharCount = 0
$MapCount = 0

# ---- skills --------------------------------------------------------------
if (Test-Path $SkillDir) {
    Get-ChildItem $SkillDir -Filter *.json | Sort-Object Name | ForEach-Object {
        $src = "skills/" + $_.BaseName
        $d = Read-Json $_.FullName $src
        if ($null -eq $d) { return }

        $id = Prop $d 'id'
        if ($null -eq $id) { Fail $src "缺少 id"; return }
        if ($id -ne $_.BaseName) { Fail $src ("id='{0}' 与文件名不一致" -f $id) }
        if ($SkillIds.ContainsKey($id)) { Fail $src ("技能 id 重复: " + $id) }
        $SkillIds[$id] = $true

        if ((Prop $d 'format') -ne 1) { Fail $src "format 必须为 1" }
        if (-not (Need $d 'name' $src)) { }
        $name = Prop $d 'name'
        if ($null -ne $name -and -not (Prop $name 'en')) { Fail $src "name.en 不能为空" }

        $trigger = Prop $d 'trigger'
        if (-not (Need $d 'trigger' $src)) { }
        if ($null -ne $trigger) {
            $kind = Prop $trigger 'kind'
            if ($SkillKinds -notcontains $kind) { Fail $src ("trigger.kind='{0}' 不合法" -f $kind) }
            else { $SkillTriggerKinds[$id] = $kind }
            InRange $trigger 'cooldown' 0.5 60 $src
            InRange $trigger 'hpBelow' 0.0 1.0 $src
        }

        $charge = Prop $d 'charge'
        if ($null -ne $charge) {
            InRange $charge 'duration' 0.2 10 $src
            InRange $charge 'durationMin' 0.0 10 $src
            InRange $charge 'durationLearningCasts' 1 50 $src
            InRange $charge 'interruptImmuneCasts' 0 100 $src
            InRange $charge 'releaseSpeed' 50 2000 $src
            InRange $charge 'aimLag' 0.0 2.0 $src
            InRange $charge 'aimJitterDeg' 0.0 45 $src
            InRange $charge 'aimLagMin' 0.0 2.0 $src
            InRange $charge 'aimJitterMinDeg' 0.0 45 $src
            InRange $charge 'aimLearningCasts' 1 50 $src
            InRange $charge 'ramDamageScale' 0.0 5.0 $src
            InRange $charge 'turnSpeed' 30 1440 $src
            $durMin = Prop $charge 'durationMin'
            $durMax = Prop $charge 'duration'
            if ($null -ne $durMin -and $null -ne $durMax -and [double]$durMin -gt [double]$durMax) {
                Fail $src "durationMin 不能大于 duration（否则越放越慢）"
            }
            $lagMin = Prop $charge 'aimLagMin'
            $lagMax = Prop $charge 'aimLag'
            if ($null -ne $lagMin -and $null -ne $lagMax -and [double]$lagMin -gt [double]$lagMax) {
                Fail $src "aimLagMin 不能大于 aimLag（否则越放越不准）"
            }
            $jitMin = Prop $charge 'aimJitterMinDeg'
            $jitMax = Prop $charge 'aimJitterDeg'
            if ($null -ne $jitMin -and $null -ne $jitMax -and [double]$jitMin -gt [double]$jitMax) {
                Fail $src "aimJitterMinDeg 不能大于 aimJitterDeg（否则越放越不准）"
            }
        }

        # 蓄力技能靠 charge 生效，引力/大招技能靠 gravity / omnipull，铺痕技能靠 trail，
        # 火雨靠 meteor，环绕小球靠 orbit，都可以没有 modifiers
        $mods = ArrOf $d 'modifiers'
        $gravity = Prop $d 'gravity'
        $omnipull = Prop $d 'omnipull'
        $trail = Prop $d 'trail'
        if ($null -ne $trail) {
            $trailStyle = Prop $trail 'style'
            if ($null -ne $trailStyle -and $trailStyle -notin @('patch', 'shard')) {
                Fail $src ("trail.style='{0}' 不合法（只有 patch / shard）" -f $trailStyle)
            }
        }
        $burst = Prop $d 'burst'
        $meteor = Prop $d 'meteor'
        $orbit = Prop $d 'orbit'
        $hook = Prop $d 'hook'
        $siphon = Prop $d 'siphon'
        $vessel = Prop $d 'vessel'
        $pack = Prop $d 'pack'
        $slam = Prop $d 'slam'
        $beam = Prop $d 'beam'
        $mine = Prop $d 'mine'
        $boomerang = Prop $d 'boomerang'
        $aura = Prop $d 'aura'
        $detonate = Prop $d 'detonate'
        $strike = Prop $d 'strike'
        $mark = Prop $d 'mark'
        $missile = Prop $d 'missile'
        $chaos = Prop $d 'chaos'
        $status = Prop $d 'status'
        $patch = Prop $d 'patch'
        $stance = Prop $d 'stance'
        $hazardCast = Prop $d 'hazardOnCast'
        $hazardWall = Prop $d 'hazardOnWall'
        $hasBlock = $null -ne $charge -or $null -ne $gravity -or $null -ne $omnipull -or
            $null -ne $trail -or $null -ne $burst -or $null -ne $meteor -or $null -ne $orbit -or
            $null -ne $hook -or $null -ne $siphon -or $null -ne $vessel -or $null -ne $pack -or
            $null -ne $slam -or $null -ne $beam -or
            $null -ne $mine -or $null -ne $boomerang -or $null -ne $aura -or
            $null -ne $detonate -or $null -ne $strike -or $null -ne $mark -or
            $null -ne $missile -or $null -ne $chaos -or
            $null -ne $status -or $null -ne $patch -or $null -ne $stance -or
            $null -ne $hazardCast -or $null -ne $hazardWall
        if ($mods.Count -eq 0 -and -not $hasBlock) {
            Fail $src "modifiers 不能为空（也没有 charge/gravity/omnipull/trail/burst/meteor/orbit/hook/siphon/vessel/pack/slam/beam/mine/boomerang/aura/detonate/strike/mark/missile/chaos/status/patch/stance/hazardOnCast/hazardOnWall）"
        }
        foreach ($m in $mods) {
            if ($null -eq $m) { continue }
            $op = Prop $m 'op'
            if ($SkillOps -notcontains $op) { Fail $src ("modifier.op='{0}' 不合法" -f $op) }
            InRange $m 'duration' 0.0 120 $src
            InRange $m 'factor' 0.0 1.0 $src
            InRange $m 'value' -100000 100000 $src
            InRange $m 'minSpeed' 0 1800 $src
            InRange $m 'push' 0 600 $src
            if ($op -eq 'pierce' -and [double](Prop $m 'value') -le 0) {
                Fail $src "pierce 的 value（每次穿过的伤害）必须大于 0"
            }
            if ($op -eq 'wall_gain' -and ([double](Prop $m 'value') -lt -0.5 -or [double](Prop $m 'value') -gt 0.5)) {
                Fail $src "wall_gain 的 value（撞墙速度比例）必须落在 -0.5~0.5（负数 = 掉速）"
            }
            InRange $m 'cap' 0.0 1.0 $src
            InRange $m 'capWindow' 0.0 60 $src
        }

        if ($null -ne $gravity) {
            InRange $gravity 'range' 1 2000 $src
            InRange $gravity 'rangeMax' 1 2000 $src
            InRange $gravity 'accel' 0 6000 $src
            InRange $gravity 'coreFactor' 0.01 1.0 $src
            InRange $gravity 'damage' 0 500 $src
            InRange $gravity 'damageMax' 0 500 $src
            InRange $gravity 'growthSeconds' 0.1 600 $src
            InRange $gravity 'dpsEdge' 0 100 $src
            InRange $gravity 'dpsCenter' 0 100 $src
            InRange $gravity 'tickInterval' 0.01 10 $src
            InRange $gravity 'teleportGuard' 0 30 $src
            InRange $gravity 'teleportMinDist' 0 3000 $src
            $dmg = Prop $gravity 'damage'
            $dmgMax = Prop $gravity 'damageMax'
            if ($null -ne $dmg -and $null -ne $dmgMax -and [double]$dmgMax -lt [double]$dmg) {
                Fail $src "gravity.damageMax 不能小于 damage（否则伤害不成长）"
            }
            $rangeMax = Prop $gravity 'rangeMax'
            $rangeMin = Prop $gravity 'range'
            if ($null -ne $rangeMax -and $null -ne $rangeMin -and [double]$rangeMax -lt [double]$rangeMin) {
                Fail $src "gravity.rangeMax 不能小于 range（否则越打越小）"
            }
        }

        if ($null -ne $omnipull) {
            InRange $omnipull 'rangeFrom' 1 2000 $src
            InRange $omnipull 'rangeTo' 1 2000 $src
            InRange $omnipull 'accel' 0 6000 $src
            InRange $omnipull 'durationFrom' 0.2 20 $src
            InRange $omnipull 'durationTo' 0.2 20 $src
            InRange $omnipull 'damageFrom' 0 500 $src
            InRange $omnipull 'damageTo' 0 500 $src
            InRange $omnipull 'growthSeconds' 0.1 600 $src
            InRange $omnipull 'dpsEdge' 0 100 $src
            InRange $omnipull 'dpsCenter' 0 100 $src
            if ([double](Prop $omnipull 'rangeTo') -lt [double](Prop $omnipull 'rangeFrom')) {
                Fail $src "omnipull.rangeTo 不能小于 rangeFrom（越放越弱）"
            }
            if ([double](Prop $omnipull 'durationTo') -lt [double](Prop $omnipull 'durationFrom')) {
                Fail $src "omnipull.durationTo 不能小于 durationFrom（越放越短）"
            }
        }

        if ($null -ne $trail) {
            InRange $trail 'radius' 1 400 $src
            InRange $trail 'life' 0 60 $src
            InRange $trail 'lifeMax' 0 60 $src
            InRange $trail 'growthSeconds' 0.1 600 $src
            InRange $trail 'spacing' 0 600 $src
            InRange $trail 'maxPatches' 1 64 $src
            InRange $trail 'selfScale' 0.5 4 $src
            InRange $trail 'foeScale' 0.01 1 $src
            InRange $trail 'foeSpeedFloor' 0 1200 $src
            InRange $trail 'chillSeconds' 0 30 $src
            InRange $trail 'chillDecay' 0 1 $src
            InRange $trail 'dps' 0 100 $src
            InRange $trail 'burstDamage' 0 500 $src
            InRange $trail 'frozenSeconds' 0 10 $src
            InRange $trail 'frozenScale' 0 1 $src
            InRange $trail 'frozenDamageScale' 1 10 $src
            $trailLife = [double](Prop $trail 'life')
            if ($trailLife -gt 0 -and [double](Prop $trail 'lifeMax') -lt $trailLife) {
                Fail $src "trail.lifeMax 不能小于 life（否则痕迹不会变长）"
            }
            if ([double](Prop $trail 'selfScale') -lt 1.0) {
                Fail $src "trail.selfScale 不能小于 1（自己的痕迹反而拖慢自己）"
            }
        }

        $burst = Prop $d 'burst'
        if ($null -ne $burst) {
            InRange $burst 'threshold' 1 1800 $src
            InRange $burst 'thresholdStep' 0 1800 $src
            InRange $burst 'thresholdMax' 0 1800 $src
            InRange $burst 'cooldown' 0 60 $src
            InRange $burst 'resetSpeed' 0 1800 $src
            InRange $burst 'selfDamage' 0 500 $src
            InRange $burst 'radius' 1 1000 $src
            InRange $burst 'damage' 0 500 $src
            InRange $burst 'push' 0 600 $src
            if ([double](Prop $burst 'resetSpeed') -ge [double](Prop $burst 'threshold')) {
                Fail $src "burst.resetSpeed 必须小于 threshold（否则会连环爆）"
            }
        }

        $meteor = Prop $d 'meteor'
        if ($null -ne $meteor) {
            InRange $meteor 'count' 1 64 $src
            InRange $meteor 'spread' 0 10 $src
            InRange $meteor 'fallTime' 0.01 5 $src
            InRange $meteor 'radius' 1 400 $src
            InRange $meteor 'damage' 0 500 $src
            InRange $meteor 'selfHeal' 0 200 $src
        }

        $orbit = Prop $d 'orbit'
        if ($null -ne $orbit) {
            InRange $orbit 'count' 1 8 $src
            InRange $orbit 'countMax' 1 8 $src
            InRange $orbit 'growthSeconds' 0.1 600 $src
            InRange $orbit 'radius' 1 400 $src
            InRange $orbit 'orbRadius' 0.5 60 $src
            InRange $orbit 'spinDeg' -720 720 $src
            InRange $orbit 'damage' 0 500 $src
            InRange $orbit 'push' 0 600 $src
            InRange $orbit 'respawn' 0 30 $src
            InRange $orbit 'contactCooldown' 0 30 $src
            InRange $orbit 'launchInterval' 0 30 $src
            InRange $orbit 'launchSpeed' 0 3000 $src
            InRange $orbit 'launchRange' 0 2000 $src
            InRange $orbit 'launchDamage' 0 500 $src
            InRange $orbit 'launchRadius' 0 60 $src
            if ([double](Prop $orbit 'launchInterval') -gt 0) {
                if ([double](Prop $orbit 'launchSpeed') -le 0) {
                    Fail $src "orbit.launchSpeed 必须大于 0（否则板射不出去）"
                }
                if ([double](Prop $orbit 'launchRange') -le 0) {
                    Fail $src "orbit.launchRange 必须大于 0（否则板一出膛就消失）"
                }
            }
            $orbCount = Prop $orbit 'count'
            $orbMax = Prop $orbit 'countMax'
            if ($null -ne $orbCount -and $null -ne $orbMax -and [int]$orbMax -lt [int]$orbCount) {
                Fail $src "orbit.countMax 不能小于 count（否则球会越打越少）"
            }
        }

        if ($null -ne $hook) {
            InRange $hook 'range' 1 2000 $src
            InRange $hook 'speed' 1 3000 $src
            InRange $hook 'radius' 1 60 $src
            InRange $hook 'pullAccel' 1 6000 $src
            InRange $hook 'pullSeconds' 0.05 3 $src
            InRange $hook 'pullMaxDist' 0 3000 $src
            InRange $hook 'damage' 0 500 $src
            InRange $hook 'stunSeconds' 0 3 $src
            InRange $hook 'damageStep' 0 100 $src
            InRange $hook 'damageMax' 0 1000 $src
            InRange $hook 'stunStep' 0 0.5 $src
            InRange $hook 'stunMax' 0 5 $src
            if ($SkillTriggerKinds[$id] -ne 'cooldown') {
                Fail $src "hook 只能配 trigger.kind = cooldown"
            }
            if ([double](Prop $hook 'damageMax') -lt [double](Prop $hook 'damage')) {
                Fail $src "hook.damageMax 不能小于 damage（否则伤害不成长）"
            }
            if ([double](Prop $hook 'stunMax') -lt [double](Prop $hook 'stunSeconds')) {
                Fail $src "hook.stunMax 不能小于 stunSeconds（否则眩晕不成长）"
            }
        }

        # ---- ADR-040 的九个新块 + ADR-042 的血管 / 血包 + ADR-044 的导弹 / 混沌 ----
        # 崩地 / 光束例外：可以挂在 on_hit / on_hit_by 上做「挨打反打」（ADR-053）。
        # 事件触发没有前摇流程，所以这两种必须 windup = 0。
        $HitTriggered = $SkillTriggerKinds[$id] -eq 'on_hit' -or $SkillTriggerKinds[$id] -eq 'on_hit_by'
        $CounterBlock = $HitTriggered -and ($null -ne $slam -or $null -ne $beam)
        if ((($null -ne $siphon -or $null -ne $vessel -or
              $null -ne $boomerang -or $null -ne $detonate -or $null -ne $missile) -or
             ((-not $CounterBlock) -and ($null -ne $slam -or $null -ne $beam))) -and
            $SkillTriggerKinds[$id] -ne 'cooldown') {
            Fail $src "siphon/vessel/slam/beam/boomerang/detonate/missile 只能配 trigger.kind = cooldown（slam / beam 例外，可配 on_hit / on_hit_by）"
        }
        if ($CounterBlock) {
            $windupValue = 0.0
            if ($null -ne $slam) {
                $windupValue = [double](Prop $slam 'windup')
            } elseif ($null -ne $beam) {
                $windupValue = [double](Prop $beam 'windup')
            }
            if ($windupValue -gt 0.0) {
                Fail $src "on_hit / on_hit_by 的 slam / beam 没有前摇，windup 必须为 0"
            }
        }
        # 定罪也能做常驻被动（ADR-045：审判的定罪永久标最近的 3 个对手）
        if ($null -ne $mark -and $SkillTriggerKinds[$id] -ne 'cooldown' -and
            $SkillTriggerKinds[$id] -ne 'passive') {
            Fail $src "mark 只能配 trigger.kind = cooldown 或 passive"
        }
        # 地雷既可以主动施放，也可以做常驻被动（ADR-044 把工兵的地雷改成了被动）
        if ($null -ne $mine -and $SkillTriggerKinds[$id] -ne 'cooldown' -and
            $SkillTriggerKinds[$id] -ne 'passive') {
            Fail $src "mine 只能配 trigger.kind = cooldown 或 passive"
        }
        # 混沌碰撞是纯被动：没有施放动作，只在碰撞之后改速度
        if ($null -ne $chaos -and $SkillTriggerKinds[$id] -ne 'passive') {
            Fail $src "chaos 只能配 trigger.kind = passive"
        }
        if ($null -ne $siphon) {
            InRange $siphon 'radius' 1 2000 $src
            InRange $siphon 'damage' 0 500 $src
            InRange $siphon 'selfHeal' 0 500 $src
        }
        if ($null -ne $vessel) {
            InRange $vessel 'castRange' 1 2000 $src
            InRange $vessel 'speed' 1 3000 $src
            InRange $vessel 'radius' 1 60 $src
            InRange $vessel 'duration' 0.1 10 $src
            InRange $vessel 'damage' 0 500 $src
            InRange $vessel 'selfHeal' 0 500 $src
        }
        if ($null -ne $pack) {
            InRange $pack 'ratio' 0 1 $src
            InRange $pack 'maxAlive' 1 8 $src
            InRange $pack 'life' 0 120 $src
            InRange $pack 'selfLock' 0 10 $src
        }
        if ($null -ne $slam) {
            InRange $slam 'windup' 0 10 $src
            InRange $slam 'radius' 1 1000 $src
            InRange $slam 'damage' 0 500 $src
            InRange $slam 'push' 0 1000 $src
            InRange $slam 'selfScale' 1 2 $src
            InRange $slam 'selfScaleSeconds' 0 10 $src
        }
        if ($null -ne $beam) {
            InRange $beam 'windup' 0 10 $src
            InRange $beam 'length' 1 4000 $src
            InRange $beam 'width' 1 400 $src
            InRange $beam 'damage' 0 500 $src
            InRange $beam 'push' 0 1000 $src
            InRange $beam 'segments' 1 6 $src
            InRange $beam 'falloff' 0.01 1 $src
        }
        if ($null -ne $mine) {
            InRange $mine 'maxAlive' 1 8 $src
            InRange $mine 'triggerRadius' 1 500 $src
            InRange $mine 'fuse' 0 5 $src
            InRange $mine 'blastRadius' 1 600 $src
            InRange $mine 'damage' 0 500 $src
            InRange $mine 'push' 0 1000 $src
            InRange $mine 'chainRadius' 0 600 $src
        }
        if ($null -ne $missile) {
            InRange $missile 'count' 1 64 $src
            InRange $missile 'spread' 0 10 $src
            InRange $missile 'fallTime' 0.01 5 $src
            InRange $missile 'radius' 1 400 $src
            InRange $missile 'damage' 0 500 $src
            InRange $missile 'selfDamageScale' 0 1 $src
            InRange $missile 'areaRadius' 1 800 $src
            InRange $missile 'repelSpeed' 0 2000 $src
            $center = Prop $missile 'center'
            if ($null -ne $center -and @('foe', 'self', 'midpoint') -notcontains $center) {
                Fail $src ("missile.center='{0}' 不合法（foe / self / midpoint）" -f $center)
            }
        }
        if ($null -ne $chaos) {
            InRange $chaos 'jitterDeg' 0 45 $src
        }
        if ($null -ne $boomerang) {
            InRange $boomerang 'range' 1 2000 $src
            InRange $boomerang 'speed' 1 3000 $src
            InRange $boomerang 'radius' 1 60 $src
            InRange $boomerang 'damage' 0 500 $src
            InRange $boomerang 'catchBonus' 0 4 $src
            InRange $boomerang 'catchRefund' 0 1 $src
        }
        if ($null -ne $aura) {
            InRange $aura 'radius' 1 1000 $src
            InRange $aura 'dps' 0 100 $src
            InRange $aura 'stackInterval' 0.05 10 $src
            InRange $aura 'stackMax' 1 20 $src
            InRange $aura 'stackClear' 0 30 $src
        }
        if ($null -ne $detonate) {
            InRange $detonate 'radius' 1 1000 $src
            InRange $detonate 'damagePerStack' 0 500 $src
            InRange $detonate 'maxStacks' 1 20 $src
        }
        if ($null -ne $strike) {
            InRange $strike 'interval' 0.1 120 $src
            InRange $strike 'warnTime' 0.05 10 $src
            InRange $strike 'radius' 1 600 $src
            InRange $strike 'damage' 0 500 $src
            InRange $strike 'followSeconds' 0 10 $src
        }
        if ($null -ne $mark) {
            # ADR-045：seconds = 0 表示「不过期」（被动款每步重刷目标），所以下限是 0 不是 0.1
            $markSeconds = Prop $mark 'seconds'
            if ($null -ne $markSeconds -and
                ([double]$markSeconds -lt 0 -or [double]$markSeconds -gt 60)) {
                Fail $src ("mark.seconds={0} 超出范围 [0, 60]（0 = 不过期）" -f $markSeconds)
            }
            InRange $mark 'damageScale' 1 5 $src
            InRange $mark 'targets' 1 8 $src
            InRange $mark 'slowScale' 0 1 $src
            InRange $mark 'dealtScale' 0 1 $src
        }

        $vfxs = ArrOf $d 'vfx'
        foreach ($v in $vfxs) {
            if ($null -eq $v) { continue }
            if ($VfxTypes -notcontains (Prop $v 'type')) { Fail $src ("vfx.type='{0}' 不合法" -f (Prop $v 'type')) }
            if ($VfxOns -notcontains (Prop $v 'on')) { Fail $src ("vfx.on='{0}' 不合法" -f (Prop $v 'on')) }
            CheckColor $v 'color' $src
        }

        $SkillCount++
    }
} else {
    Fail 'skills/' '目录不存在'
}

# ---- characters ----------------------------------------------------------
if (Test-Path $CharDir) {
    Get-ChildItem $CharDir -Directory | Sort-Object Name | ForEach-Object {
        $dirName = $_.Name
        $src = "characters/" + $dirName
        $jsonPath = Join-Path $_.FullName 'character.json'
        if (-not (Test-Path $jsonPath)) { Fail $src "缺少 character.json"; return }

        $d = Read-Json $jsonPath $src
        if ($null -eq $d) { return }

        $id = Prop $d 'id'
        if ($null -eq $id) { Fail $src "缺少 id" }
        elseif ($id -ne $dirName) { Fail $src ("id='{0}' 与目录名不一致" -f $id) }

        if ((Prop $d 'format') -ne 1) { Fail $src "format 必须为 1" }

        $skin = Prop $d 'skin'
        if (-not (Need $d 'skin' $src)) { } 
        if ($null -ne $skin) {
            $tex = Prop $skin 'texture'
            if (-not $tex) { Fail $src "skin.texture 不能为空" }
            elseif (-not (Test-Path (Join-Path $_.FullName $tex))) { Fail $src ("贴图不存在: " + $tex) }
            InRange $skin 'scale' 0.1 8 $src
            CheckColor $skin 'tint' $src
            $shape = Prop $skin 'shape'
            if ($null -ne $shape -and $shape -notin @('sprite', 'triangle')) {
                Fail $src ("skin.shape 只能是 sprite 或 triangle: " + $shape)
            }
        }

        $hitbox = Prop $d 'hitbox'
        if (-not (Need $d 'hitbox' $src)) { }
        if ($null -ne $hitbox) {
            if ((Prop $hitbox 'shape') -ne 'circle') { Fail $src "hitbox.shape 目前只支持 'circle'" }
            InRange $hitbox 'radius' 6 120 $src
            InRange $hitbox 'contact' 0 10 $src
        }

        $stats = Prop $d 'stats'
        if (-not (Need $d 'stats' $src)) { }
        if ($null -ne $stats) {
            InRange $stats 'mass' 0.2 20 $src
            InRange $stats 'massMax' 0 20 $src
            InRange $stats 'massRamp' 0 600 $src
            InRange $stats 'restitution' 0.0 1.0 $src
            InRange $stats 'maxHp' 10 10000 $src
            InRange $stats 'startSpeed' 0 1800 $src
            InRange $stats 'speedCap' 0 1800 $src
            $massMax = Prop $stats 'massMax'
            $mass = Prop $stats 'mass'
            if ($null -ne $massMax -and $null -ne $mass -and [double]$massMax -gt 0 -and [double]$massMax -lt [double]$mass) {
                Fail $src "stats.massMax 不能小于 mass（否则越打越轻）"
            }
        }

        if (-not (Need $d 'skills' $src)) { }
        $skills = ArrOf $d 'skills'
        # 规则：每个角色最多 1 个主动技能（cooldown / manual），被动不限
        $activeSkills = @()
        foreach ($s in $skills) {
            if (-not $SkillIds.ContainsKey($s)) { Fail $src ("引用了不存在的技能: " + $s); continue }
            $kind = $SkillTriggerKinds[$s]
            if ($kind -eq 'cooldown' -or $kind -eq 'manual') { $activeSkills += $s }
        }
        if ($activeSkills.Count -gt 1) {
            Fail $src ("每个角色最多 1 个主动技能（cooldown/manual），当前 {0} 个: {1}" -f $activeSkills.Count, ($activeSkills -join ', '))
        }

        $CharCount++
    }
} else {
    Fail 'characters/' '目录不存在'
}

# ---- maps ----------------------------------------------------------------
if (Test-Path $MapDir) {
    Get-ChildItem $MapDir -Directory | Sort-Object Name | ForEach-Object {
        $dirName = $_.Name
        $src = "maps/" + $dirName
        $jsonPath = Join-Path $_.FullName 'map.json'
        if (-not (Test-Path $jsonPath)) { Fail $src "缺少 map.json"; return }

        $d = Read-Json $jsonPath $src
        if ($null -eq $d) { return }

        if ((Prop $d 'id') -ne $dirName) { Fail $src "id 与目录名不一致" }
        if ((Prop $d 'format') -ne 1) { Fail $src "format 必须为 1" }

        $size = ArrOf $d 'size'
        if ($size.Count -ne 2) { Fail $src "size 必须是 [w, h]" }
        else {
            if ([double]$size[0] -lt 640 -or [double]$size[0] -gt 3840) { Fail $src ("size[0]={0} 超出 640-3840" -f $size[0]) }
            if ([double]$size[1] -lt 480 -or [double]$size[1] -gt 2160) { Fail $src ("size[1]={0} 超出 480-2160" -f $size[1]) }
        }

        InRange $d 'spawnMinDistanceRatio' 0.05 0.9 $src

        # 出生点由引擎在开局随机生成（2026-11-16 起地图不再写 spawns）。
        # 这里只查「场地放不放得下」：可用矩形的对角线必须够两个球的最小间距，
        # 否则无论怎么随机都必然贴脸。球半径按全体角色的最大值算。
        if ($size.Count -eq 2) {
            $maxRadius = 18.0
            if (Test-Path $CharDir) {
                foreach ($cdir in @(Get-ChildItem $CharDir -Directory)) {
                    $charJson = Join-Path $cdir.FullName 'character.json'
                    if (-not (Test-Path $charJson)) { continue }
                    $charDef = $null
                    try { $charDef = (Get-Content -Raw -Encoding UTF8 $charJson | ConvertFrom-Json) } catch { }
                    $charHitbox = Prop $charDef 'hitbox'
                    if ($null -eq $charHitbox) { continue }
                    $charRadius = Prop $charHitbox 'radius'
                    if ($null -ne $charRadius -and [double]$charRadius -gt $maxRadius) {
                        $maxRadius = [double]$charRadius
                    }
                }
            }

            $w = [double]$size[0]
            $h = [double]$size[1]
            $wall = 6.0
            $theme = Prop $d 'theme'
            if ($null -ne $theme) {
                $wt = Prop $theme 'wallThickness'
                if ($null -ne $wt) { $wall = [double]$wt }
            }
            $inset = $wall + $maxRadius + 8.0
            $usableW = $w - $inset * 2.0
            $usableH = $h - $inset * 2.0
            $ratio = 0.25
            $ratioVal = Prop $d 'spawnMinDistanceRatio'
            if ($null -ne $ratioVal) { $ratio = [double]$ratioVal }
            $shortSide = [Math]::Min($w, $h) - $wall * 2.0
            if ($shortSide -lt 64) { $shortSide = 64 }
            $minSpawnDist = $shortSide * $ratio
            $diag = 0.0
            if ($usableW -gt 0 -and $usableH -gt 0) {
                $diag = [Math]::Sqrt($usableW * $usableW + $usableH * $usableH)
            }
            if ($diag -lt $minSpawnDist) {
                Fail $src ("场地太小：可用区域对角线 {0} px < 随机出生最小间距 {1} px" -f [int]$diag, [int]$minSpawnDist)
            }
        }

        $phys = Prop $d 'physics'
        if ($null -ne $phys) {
            InRange $phys 'wallRestitution' 0.0 1.0 $src
            InRange $phys 'bounceJitterDeg' 0.0 5.0 $src
            InRange $phys 'maxSpeed' 100 5000 $src
            InRange $phys 'damageScale' 0.0 10 $src
            $esc = Prop $phys 'escape'
            if ($null -ne $esc) {
                InRange $esc 'speed' 0 1200 $src
                InRange $esc 'seconds' 0 30 $src
                InRange $esc 'boost' 0 5000 $src
                InRange $esc 'cooldown' 0 60 $src
            }
        }

        $shrink = Prop $d 'shrink'
        if ($null -ne $shrink) {
            InRange $shrink 'firstAt' 5 300 $src
            InRange $shrink 'interval' 3 120 $src
            InRange $shrink 'step' 0.01 0.2 $src
            InRange $shrink 'minInset' 0.0 1.0 $src
            InRange $shrink 'damagePerSec' 0.0 50 $src
            InRange $shrink 'lullTrigger' 0.0 60 $src
        }

        $obstacles = ArrOf $d 'obstacles'
        if ($obstacles.Count -gt 12) { Fail $src "obstacles 最多 12 个" }

        # 随机事件模板：位置不写，运行时用独立 Rng 抽样
        CheckHazards $src (ArrOf $d 'hazards') $true

        # 缩圈压碎障碍的爆炸伤害（不写就是关的）
        $crush = Prop $d 'crush'
        if ($null -ne $crush) {
            InRange $crush 'radius' 20 600 $src
            InRange $crush 'damage' 0 500 $src
            if ((Prop $crush 'enabled') -eq $true -and [double](Prop $crush 'damage') -le 0) {
                Fail $src "crush 开着但 damage 是 0（等于只冒个特效）"
            }
        }

        $MapCount++
    }
} else {
    Fail 'maps/' '目录不存在'
}

# ---- betting/economy -----------------------------------------------------
# 竞猜数值（ADR-062）：loader 缺文件会退回内置默认值，但仓库里必须有这份文件，
# 否则「改数值不用改代码」就是空话，所以这里按 error 处理。
$EconomyFile = Join-Path $Root 'betting\economy.json'
if (-not (Test-Path $EconomyFile)) {
    Fail 'betting/economy' '缺少 economy.json：竞猜模式没有可调数值'
} else {
    $e = Read-Json $EconomyFile 'betting/economy'
    if ($null -ne $e) {
        if ((Prop $e 'format') -ne 1) { Fail 'betting/economy' 'format 必须为 1' }
        foreach ($field in @('startingCash', 'minStake', 'maxStake', 'vig',
                             'reopenPrice', 'window1At', 'windowSeconds')) {
            if (-not (Need $e $field 'betting/economy')) { }
        }
        InRange $e 'startingCash' 1 10000000 'betting/economy'
        InRange $e 'minStake' 1 1000000 'betting/economy'
        InRange $e 'maxStake' 1 1000000 'betting/economy'
        InRange $e 'vig' 0.0 0.5 'betting/economy'
        InRange $e 'reopenPrice' 0 100000 'betting/economy'
        InRange $e 'window1At' 0 600 'betting/economy'
        InRange $e 'windowSeconds' 0.1 60 'betting/economy'

        $minStake = Prop $e 'minStake'
        $maxStake = Prop $e 'maxStake'
        if ($null -ne $minStake -and $null -ne $maxStake -and
            [double]$maxStake -lt [double]$minStake) {
            Fail 'betting/economy' 'maxStake 不能小于 minStake'
        }

        # insurancePremium 故意不写：它是 §6 按赔率算出来的派生值，不是常数。
        if (-not (Need $e 'intelPrice' 'betting/economy')) { }
        $intel = Prop $e 'intelPrice'
        if ($null -ne $intel) {
            foreach ($tier in @('open', 'hidden', 'preview')) {
                if (-not (Need $intel $tier 'betting/economy.intelPrice')) { }
            }
            InRange $intel 'open' 0 100000 'betting/economy.intelPrice'
            InRange $intel 'hidden' 0 100000 'betting/economy.intelPrice'
            InRange $intel 'preview' 0 100000 'betting/economy.intelPrice'
        }
    }
}

# 全局默认事件表：地图的 map.json 没写 hazards 时整套继承它。
# 这个文件缺失 = 新地图彻底没有随机事件，所以按 error 处理。
$DefaultHazards = Join-Path $Root 'hazards\default.json'
if (-not (Test-Path $DefaultHazards)) {
    Fail 'hazards/default' '缺少 default.json：没写 hazards 的地图将不会有任何随机事件'
} else {
    $defaultJson = Read-Json $DefaultHazards 'hazards/default'
    if ($null -ne $defaultJson) {
        if ($null -eq (Prop $defaultJson 'hazards')) {
            Fail 'hazards/default' '缺少 hazards 数组'
        } else {
            CheckHazards 'hazards/default' (Prop $defaultJson 'hazards') $false
        }
    }
}

# 空目录：loader 要求 characters/ 与 maps/ 都非空，否则拒绝启动。
# 不拦的话这里会打 [ok] exit 0，是最典型的「门禁绿、游戏起不来」。
if ($CharCount -eq 0) { Fail 'characters/' '没有解析到任何角色（loader 会拒绝启动）' }
if ($MapCount -eq 0) { Fail 'maps/' '没有解析到任何地图（loader 会拒绝启动）' }

# ---- summary -------------------------------------------------------------
Write-Host ''
if ($script:Errors -gt 0) {
    Write-Host ("FAILED: {0} error(s), {1} warning(s)" -f $script:Errors, $script:Warns) -ForegroundColor Red
    exit 1
}
Pass ("{0} characters, {1} skills, {2} maps" -f $CharCount, $SkillCount, $MapCount)
if ($script:Warns -gt 0) { Write-Host ("{0} warning(s)" -f $script:Warns) -ForegroundColor Yellow }
exit 0
