(() => {
  const get = id => document.getElementById(id);
  const request = DeviceUI.request;
  /* History is fetched only by explicit user clicks. */
  let historyLoading = false;
  const historyKinds = {boot:'起動', accepted:'要求受信', rejected:'要求拒否', before:'操作前',
    after:'状態確定', occupancy:'在室変化', ir_sent:'IR送信',
    ir_failed:'IR送信エラー', ir_missing:'IRデータ未登録', observed:'5秒後の照度', observation_cancelled:'観測中止（後続IR送信）',
    settings:'設定', matter_report:'Matter状態通知', ir_received:'IR受信'};
  const historySources = {system:'システム', matter:'Matter', web:'Web', button:'ボタン', ir:'リモコン', occupancy:'人感'};
  const historyTargets = ['照明', '人感連動', '常夜灯'];
  const historyActions = ['OFF', 'ON', '切り替え'];
  function sensingText(event) {
    const motion = event.idle_seconds < 0 ? '人感検知履歴なし' : `最終人感検知から${event.idle_seconds}秒`;
    return `${event.flags & 8 ? '在室' : '不在'}／${motion}／照度${event.brightness}%`;
  }
  function summarizeHistory(events) {
    const groups = new Map();
    for (const event of events) {
      const key = event.operation_id ? `operation-${event.operation_id}` : `event-${event.seq}`;
      if (!groups.has(key)) groups.set(key, []);
      groups.get(key).push(event);
    }
    return [...groups.values()].map(items => {
      const first = items[0];
      const find = kind => items.find(event => event.kind === kind);
      const before = find('before'), after = find('after'), received = find('ir_received');
      const requested = find('accepted') || find('rejected') || before;
      const lines = [];
      let title;
      if (!first.operation_id) {
        title = first.kind === 'occupancy' ? (first.flags & 8 ? '在室になった' : '不在になった')
          : historyKinds[first.kind] || first.kind;
        if (['occupancy', 'settings', 'matter_report'].includes(first.kind)) lines.push(sensingText(first));
        if (first.kind === 'settings') lines.push(`消灯時間${first.timeout_seconds}秒／明るさ閾値${first.threshold}%／照度連動${first.flags & 32 ? 'ON' : 'OFF'}`);
      } else {
        if (received) {
          title = received.detail ? `リモコンから照明${historyActions[received.action]}信号` : '未登録のIR信号を受信';
        } else if (requested && requested.source === 'ir') {
          title = 'リモコン操作（元の信号は保存範囲外）';
        } else if (requested) {
          title = requested.source === 'occupancy'
            ? (requested.action === 1 ? '人感検知により自動点灯' : '不在により自動消灯')
            : `${historySources[requested.source] || requested.source}から${historyTargets[requested.target]}${historyActions[requested.action]}`;
        } else {
          title = '操作の続き（履歴の一部が保存範囲外）';
        }
        if (find('rejected')) lines.push('要求を受け付けられませんでした');
        if (before && after) {
          const changes = historyTargets.flatMap((name, index) => {
            const bit = 1 << index;
            return (before.flags & bit) !== (after.flags & bit)
              ? [`${name}${before.flags & bit ? 'ON' : 'OFF'}→${after.flags & bit ? 'ON' : 'OFF'}`] : [];
          });
          lines.push(changes.length ? changes.join('、') : '状態の変更なし');
          if (after.target === 0 && after.source !== 'occupancy' && ((before.flags ^ after.flags) & 2))
            lines.push(`${before.flags & 8 ? '在室' : '不在'}中の照明操作に連動して、人感連動を${after.flags & 2 ? 'ON' : 'OFF'}にしました`);
          if (received && received.detail && after.target === 1)
            lines.push('同じ照明状態のIR信号を受信したため、人感連動を切り替えました');
          if (after.target === 2 && (after.flags & 4) && changes.length)
            lines.push('常夜灯への切り替えに連動して状態を変更しました');
        } else if (before) {
          lines.push('操作結果の記録はまだありません');
        } else if (after) {
          lines.push('操作前の履歴が保存範囲外のため、変更前の状態は不明です');
        }
        if (before) lines.push(`操作時：${sensingText(before)}`);
        else if (received) lines.push(`受信時：${sensingText(received)}`);
        const sent = find('ir_sent');
        if (sent) lines.push(`${sent.flags & 1 ? '点灯' : sent.flags & 4 ? '常夜灯' : '消灯'}IRを送信`);
        if (find('ir_failed')) lines.push(`IR送信エラー（コード${find('ir_failed').detail}）`);
        if (find('ir_missing')) lines.push('IR未送信：学習データなし');
        const observed = find('observed');
        if (observed) lines.push(`送信${(observed.detail / 1000).toFixed(1)}秒後の照度：${observed.brightness}%${before ? `（操作前${before.brightness}%）` : ''}`);
        else if (find('observation_cancelled')) lines.push('次のIR送信があったため、5秒後の観測なし');
        else if (sent) lines.push('5秒後の観測は未取得です。「履歴を更新」で確認できます');
        if (items.some(event => event.kind === 'matter_report' && event.detail))
          lines.push('Matter状態通知に失敗した記録あり（詳細参照）');
      }
      return {first, items, title, lines};
    }).reverse();
  }
  async function fetchHistory(download) {
    if (historyLoading) return;
    historyLoading = true;
    const controls = [get('history-load'), get('history-download')];
    controls.forEach(button => { button.disabled = true; });
    get('history-status').textContent = '履歴を取得しています…';
    try {
      const sentAt = Date.now();
      const first = await request('/history?limit=32');
      const receivedAt = Date.now();
      const timeSync = Number.isFinite(first.uptime_ms) ? {
        source: 'browser',
        boot_epoch_ms: (sentAt + receivedAt) / 2 - first.uptime_ms,
        round_trip_ms: receivedAt - sentAt
      } : null;
      const data = {...first, time_sync: timeSync, events: [...first.events]};
      let cursor = first.next;
      let interrupted = false;
      while (cursor < first.latest) {
        const page = await request(`/history?limit=32&boot_id=${first.boot_id}&after=${cursor}&through=${first.latest}`);
        if (page.boot_id !== first.boot_id) throw new Error('デバイスが再起動しました。「履歴を更新」を押してください。');
        interrupted = interrupted || page.gap;
        data.gap = data.gap || page.gap;
        if (page.next <= cursor) { data.gap = true; interrupted = true; break; }
        data.events.push(...page.events);
        cursor = page.next;
      }
      data.next = cursor;
      const list = get('history-events');
      list.replaceChildren();
      const groups = summarizeHistory(data.events);
      const dateFormat = timeSync ? new Intl.DateTimeFormat('ja-JP', {
        year: 'numeric', month: 'numeric', day: 'numeric', hour: 'numeric',
        minute: 'numeric', second: 'numeric', hour12: false
      }) : null;
      for (const group of groups) {
        const event = group.first;
        const row = document.createElement('tr');
        const time = document.createElement('th');
        const elapsed = `起動後 ${(event.ms / 1000).toFixed(1)}秒`;
        time.textContent = timeSync
          ? dateFormat.format(timeSync.boot_epoch_ms + event.ms) : elapsed;
        time.title = elapsed;
        const value = document.createElement('td');
        const title = document.createElement('strong');
        title.className = 'history-title';
        title.textContent = group.title;
        value.append(title);
        for (const line of group.lines) {
          const paragraph = document.createElement('div'); paragraph.className = 'history-summary-line'; paragraph.textContent = line; value.append(paragraph);
        }
        const details = document.createElement('details');
        details.className = 'history-details';
        const summary = document.createElement('summary');
        summary.textContent = `詳細（${group.items.length}件）`;
        const body = document.createElement('div'); body.className = 'history-detail-body';
        details.append(summary, body);
        if (event.operation_id) {
          const id = document.createElement('div'); id.className = 'history-operation-id'; id.textContent = `操作 #${event.operation_id}`; body.append(id);
        }
        for (const entry of group.items) {
          const line = document.createElement('div');
          line.className = 'history-detail-event';
          line.textContent = `起動後 ${(entry.ms / 1000).toFixed(3)}秒：${historyKinds[entry.kind] || entry.kind}`;
          if (['before', 'after', 'observed', 'occupancy', 'settings'].includes(entry.kind))
            line.textContent += `／${sensingText(entry)}／消灯設定${entry.timeout_seconds}秒`;
          if (entry.kind === 'ir_failed') line.textContent += `／エラーコード${entry.detail}`;
          if (entry.kind === 'ir_sent') line.textContent += `／データ数${entry.detail}`;
          if (entry.kind === 'matter_report') line.textContent += entry.detail ? '／通知失敗' : '／通知完了';
          body.append(line);
        }
        value.append(details); row.append(time, value); list.append(row);
      }
      const status = [groups.length
        ? `${groups.length}件の履歴を表示しています（詳細記録${data.events.length}件）。`
        : '表示できる履歴はありません。'];
      if (first.overwritten) status.push(`古い記録${first.overwritten}件は削除されています。`);
      if (interrupted) status.push('取得中に古い記録が削除されたため、一部の履歴が欠けています。');
      if (!timeSync) status.push('時刻は起動後の経過時間で表示しています。');
      get('history-status').textContent = status.join(' ');
      if (download) {
        const url = URL.createObjectURL(new Blob([JSON.stringify(data, null, 2)], {type:'application/json'}));
        const now = new Date();
        const pad = value => String(value).padStart(2, '0');
        const date = `${now.getFullYear()}${pad(now.getMonth() + 1)}${pad(now.getDate())}`;
        const time = `${pad(now.getHours())}${pad(now.getMinutes())}${pad(now.getSeconds())}`;
        const link = document.createElement('a');
        link.href = url;
        link.download = `light-history-${first.boot_id}-${date}-${time}.json`;
        link.click(); setTimeout(() => URL.revokeObjectURL(url), 1000);
      }
    } catch (error) {
      get('history-status').textContent = `履歴を取得できませんでした。${error.message}`;
    } finally {
      historyLoading = false; controls.forEach(button => { button.disabled = false; });
    }
  }
  get('history-load').addEventListener('click', () => fetchHistory(false));
  get('history-download').addEventListener('click', () => fetchHistory(true));
})();
