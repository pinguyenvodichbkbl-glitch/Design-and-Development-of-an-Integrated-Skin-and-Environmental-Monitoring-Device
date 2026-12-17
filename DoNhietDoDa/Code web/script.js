// =========================================================================
// 1. CẤU HÌNH KẾT NỐI TỰ ĐỘNG THEO IP HIỆN TẠI (172.20.10.2:5000)
// =========================================================================
const DEFAULT_BACKEND_IP = "172.20.10.2";
const BACKEND_BASE_URL = (window.location.port === "5000")
    ? window.location.origin
    : `http://${DEFAULT_BACKEND_IP}:5000`;

const API = {
    LATEST: `${BACKEND_BASE_URL}/api/data`,
    HISTORY: `${BACKEND_BASE_URL}/api/history`
};

const POLL_INTERVAL_MS = 2000;
let lastRenderedTimestamp = null;

// =========================================================================
// 2. KHỞI TẠO BIỂU ĐỒ ĐA ĐƯỜNG (BỀ MẶT - KHÔNG KHÍ - ĐỘ ẨM)
// =========================================================================
const ctx = document.getElementById('sensorChart').getContext('2d');
const sensorChart = new Chart(ctx, {
    type: 'line',
    data: {
        labels: [],
        datasets: [
            {
                label: 'Nhiệt độ bề mặt (°C)',
                data: [],
                borderColor: '#f97316',
                backgroundColor: 'rgba(249, 115, 22, 0.1)',
                borderWidth: 2.5,
                tension: 0.3,
                yAxisID: 'yTemp'
            },
            {
                label: 'Nhiệt độ không khí (°C)',
                data: [],
                borderColor: '#0ea5e9',
                backgroundColor: 'rgba(14, 165, 233, 0.1)',
                borderWidth: 2,
                tension: 0.3,
                yAxisID: 'yTemp'
            },
            {
                label: 'Độ ẩm (%RH)',
                data: [],
                borderColor: '#10b981',
                backgroundColor: 'rgba(16, 185, 129, 0.1)',
                borderWidth: 2,
                borderDash: [5, 5],
                tension: 0.3,
                yAxisID: 'yHum'
            }
        ]
    },
    options: {
        responsive: true,
        maintainAspectRatio: false,
        interaction: {
            mode: 'index',
            intersect: false
        },
        scales: {
            yTemp: {
                type: 'linear',
                position: 'left',
                title: { display: true, text: 'Nhiệt độ (°C)' }
            },
            yHum: {
                type: 'linear',
                position: 'right',
                min: 0,
                max: 100,
                grid: { drawOnChartArea: false },
                title: { display: true, text: 'Độ ẩm (%RH)' }
            }
        }
    }
});

// =========================================================================
// 3. CẬP NHẬT THẺ THÔNG SỐ MỚI NHẤT (/api/data)
// =========================================================================
function renderLatestCards(data) {
    const surfaceEl = document.getElementById('surface-temp');
    const airEl = document.getElementById('air-temp');
    const humEl = document.getElementById('humidity');
    const timeEl = document.getElementById('last-updated');
    const statusTextEl = document.getElementById('status-text');
    const surfaceCard = document.getElementById('surface-card');
    const alertBadge = document.getElementById('alert-badge');

    if (data.surface_temp === null || data.surface_temp === undefined) {
        surfaceEl.innerText = "--";
        airEl.innerText = "--";
        humEl.innerText = "--";
        timeEl.innerText = "Chưa có";
        statusTextEl.innerText = data.status_text || "Chờ tín hiệu từ ESP32";
        surfaceCard.classList.remove('alert-active');
        alertBadge.className = 'pill pill-normal';
        alertBadge.innerText = 'Sẵn sàng';
        setConnectionBadge('badge-waiting', 'Server sẵn sàng • Chờ ESP32 nhấn đo');
        return;
    }

    surfaceEl.innerText = Number(data.surface_temp).toFixed(2);
    airEl.innerText = Number(data.air_temp).toFixed(1);
    humEl.innerText = Number(data.humidity).toFixed(1);
    timeEl.innerText = data.last_updated || "--";
    statusTextEl.innerText = data.status_text;

    if (data.is_alert) {
        surfaceCard.classList.add('alert-active');
        alertBadge.className = 'pill pill-danger';
        alertBadge.innerText = 'CẢNH BÁO: NHIỆT CAO';
    } else {
        surfaceCard.classList.remove('alert-active');
        alertBadge.className = 'pill pill-normal';
        alertBadge.innerText = 'Bình thường';
    }

    setConnectionBadge('badge-online', 'Đã đồng bộ dữ liệu ESP32');
}

// =========================================================================
// 4. CẬP NHẬT BIỂU ĐỒ & BẢNG LỊCH SỬ (/api/history)
// =========================================================================
function renderHistory(historyPayload) {
    const records = historyPayload.records || [];
    document.getElementById('record-count').innerText = historyPayload.count || records.length;

    const recentRecords = records.slice(-20);
    sensorChart.data.labels = recentRecords.map(r => r.timestamp);
    sensorChart.data.datasets[0].data = recentRecords.map(r => r.surface_temp);
    sensorChart.data.datasets[1].data = recentRecords.map(r => r.air_temp);
    sensorChart.data.datasets[2].data = recentRecords.map(r => r.humidity);
    sensorChart.update();

    const tbody = document.getElementById('history-table-body');
    if (records.length === 0) {
        tbody.innerHTML = '<tr><td colspan="5" class="empty-row">Chưa có dữ liệu lịch sử đo</td></tr>';
        return;
    }

    const reversed = [...records].reverse();
    tbody.innerHTML = reversed.map(item => `
        <tr class="${item.is_alert ? 'row-alert' : ''}">
            <td>${item.last_updated || item.timestamp}</td>
            <td><strong>${Number(item.surface_temp).toFixed(2)} °C</strong></td>
            <td>${Number(item.air_temp).toFixed(1)} °C</td>
            <td>${Number(item.humidity).toFixed(1)} %</td>
            <td>${item.status_text}</td>
        </tr>
    `).join('');
}

function setConnectionBadge(className, text) {
    const badge = document.getElementById('connection-badge');
    const textEl = document.getElementById('connection-text');
    badge.className = `badge ${className}`;
    textEl.innerText = text;
}

// =========================================================================
// 5. LUỒNG ĐỒNG BỘ DỮ LIỆU & XỬ LÝ NÚT XÓA LỊCH SỬ
// =========================================================================
async function syncWithBackend() {
    try {
        const latestRes = await fetch(API.LATEST);
        if (!latestRes.ok) throw new Error("Lỗi gọi /api/data");
        const latestData = await latestRes.json();

        renderLatestCards(latestData);

        if (lastRenderedTimestamp === null || latestData.last_updated !== lastRenderedTimestamp) {
            lastRenderedTimestamp = latestData.last_updated;
            const historyRes = await fetch(API.HISTORY);
            if (historyRes.ok) {
                const historyData = await historyRes.json();
                renderHistory(historyData);
            }
        }
    } catch (error) {
        console.error("Lỗi kết nối Backend:", error);
        setConnectionBadge('badge-offline', 'Mất kết nối tới Backend (Port 5000)');
    }
}

document.getElementById('clear-history-btn').addEventListener('click', async () => {
    if (!confirm("Bạn có chắc muốn xóa toàn bộ lịch sử đo trên server không?")) return;
    try {
        const res = await fetch(API.HISTORY, { method: 'DELETE' });
        if (res.ok) {
            lastRenderedTimestamp = null;
            await syncWithBackend();
        }
    } catch (error) {
        alert("Không thể kết nối Backend để xóa lịch sử!");
    }
});

syncWithBackend();
setInterval(syncWithBackend, POLL_INTERVAL_MS);