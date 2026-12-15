INCLUDE PERFETTO MODULE android.startup.startups;
create temp table own as select p.pid,t.tid,t.utid,t.name as th,s.name,s.ts,s.dur,s.depth,s.id,s.parent_id from slice s join thread_track a on s.track_id=a.id join thread t using(utid) join process p using(upid) where p.name like '%ew4%' and s.dur>0;
create temp table make as select * from own where name like 'performCreate:%MainActivity';
CREATE TEMP TABLE ready AS SELECT * FROM own WHERE name = 'EW4 map background' AND tid = pid ORDER BY ts LIMIT 1;
CREATE TEMP TABLE frame AS SELECT * FROM own WHERE tid = pid AND name GLOB 'Choreographer#doFrame *'
    AND ts >= (SELECT ts + dur FROM make) ORDER BY ts LIMIT 1;
CREATE TEMP TABLE interval AS
    SELECT 'create' AS stage, pid, utid, ts, ts + dur AS stop FROM make
    UNION ALL SELECT 'first_frame', pid, utid, ts, ts + dur FROM frame
    UNION ALL SELECT 'load', pid, utid, ts + dur, (SELECT ts FROM ready) FROM frame
    UNION ALL SELECT 'map', pid, utid, ts, ts + dur FROM ready;
CREATE TEMP TABLE times AS
    SELECT i.stage, state, sum(min(x.ts+x.dur, i.stop) - max(x.ts, i.ts)) AS ns
    FROM thread_state x JOIN interval i USING(utid)
    WHERE x.ts < i.stop AND x.ts+x.dur > i.ts GROUP BY i.stage, state;
CREATE TEMP TABLE demand AS
    SELECT i.stage, x.cpu, CASE
        WHEN x.utid=i.utid THEN 'main'
        WHEN p.pid=i.pid AND t.name LIKE 'pool-%' THEN 'worker'
        WHEN p.pid=i.pid AND t.name LIKE 'Jit%' THEN 'jit'
        WHEN p.pid=i.pid THEN 'app_other'
        WHEN p.name='system_server' THEN 'system_server'
        WHEN x.utid=0 THEN 'idle'
        ELSE 'others' END AS lane,
        min(x.ts+x.dur, i.stop)-max(x.ts,i.ts) AS ns
    FROM sched x JOIN thread t USING(utid) LEFT JOIN process p USING(upid)
    CROSS JOIN interval i WHERE x.ts<i.stop AND x.ts+x.dur>i.ts;
SELECT stage, 'duration' AS metric, stop-ts AS value FROM interval
UNION ALL SELECT stage, 'thread_' || state, ns FROM times
UNION ALL SELECT stage, 'cpu_' || lane, sum(ns) FROM demand GROUP BY stage, lane
UNION ALL SELECT stage, 'cpus', count(distinct cpu) FROM demand GROUP BY stage
UNION ALL SELECT 'create', 'bitmap_count', count(*) FROM own WHERE parent_id=(SELECT id FROM make) AND name='decodeBitmap'
UNION ALL SELECT 'create', 'bitmap_elapsed', sum(dur) FROM own WHERE parent_id=(SELECT id FROM make) AND name='decodeBitmap'
UNION ALL SELECT 'startup', 'launch_' || startup_type, dur FROM android_startups WHERE package = 'org.ew4.rebuild.art.candidate1805'
UNION ALL SELECT 'startup', 'loss_stats', count(*) FROM stats WHERE severity='data_loss' AND value>0
UNION ALL SELECT 'startup', 'pid', pid FROM make
ORDER BY stage, metric;
