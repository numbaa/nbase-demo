using System;
using System.Collections.Generic;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;

namespace nbase_client
{
    public partial class MainWindow : Window
    {
        private PipeRpcClient _rpc;

        public MainWindow()
        {
            InitializeComponent();
            InitializeRpc();
        }

        private void InitializeRpc()
        {
            string pipeName = App.PipeName;
            lblPipeName.Content = pipeName;

            _rpc = new PipeRpcClient(pipeName);

            _rpc.OnLog += (msg) =>
            {
                Dispatcher.Invoke(() => AddLog(msg));
            };

            _rpc.OnConnected += () =>
            {
                Dispatcher.Invoke(() =>
                {
                    lblStatus.Content = "Connected";
                    lblStatus.Foreground = new SolidColorBrush(Colors.Green);
                    AddLog("*** Connected to nbase-app ***");
                });
            };

            _rpc.OnDisconnected += () =>
            {
                Dispatcher.Invoke(() =>
                {
                    lblStatus.Content = "Disconnected";
                    lblStatus.Foreground = new SolidColorBrush(Colors.Red);
                    AddLog("*** Disconnected from nbase-app ***");
                });
            };

            _rpc.OnRequest += (method, parameters, id) =>
            {
                Dispatcher.Invoke(() =>
                {
                    AddLog($"[SRV->CLI] Request: {method} id={id}");
                });

                // Handle server-to-client requests
                switch (method)
                {
                    case "log.message":
                        var msg = GetDictionaryValue(parameters, "message", "");
                        Dispatcher.Invoke(() => AddLog($"[SERVER] {msg}"));
                        _rpc.SendResponse(new { received = true }, id);
                        break;

                    default:
                        _rpc.SendError(-32601, $"Method not found: {method}", id);
                        break;
                }
            };

            _rpc.OnNotification += (method, parameters) =>
            {
                Dispatcher.Invoke(() =>
                {
                    AddLog($"[SRV->CLI] Notification: {method}");
                });
            };

            // Attempt connection
            Task.Run(() =>
            {
                System.Threading.Thread.Sleep(500); // Brief delay for pipe to be ready
                bool ok = _rpc.Connect();
                if (!ok)
                {
                    Dispatcher.Invoke(() =>
                    {
                        AddLog("WARNING: Failed to connect to named pipe. Retrying...");
                        System.Threading.Thread.Sleep(1000);
                    });
                    // Retry once
                    ok = _rpc.Connect();
                    if (!ok)
                    {
                        Dispatcher.Invoke(() =>
                        {
                            AddLog("ERROR: Could not connect to nbase-app. " +
                                   "Make sure nbase-app.exe is running first.");
                        });
                    }
                }
            });
        }

        // --- HTTP Test ---

        private async void BtnHttpSend_Click(object sender, RoutedEventArgs e)
        {
            if (_rpc == null || !_rpc.IsConnected)
            {
                AddLog("ERROR: Not connected to server");
                return;
            }

            string url = txtHttpUrl.Text;
            string method = ((ComboBoxItem)cmbHttpMethod.SelectedItem).Content.ToString();

            var parameters = new Dictionary<string, object>
            {
                { "url", url },
                { "method", method }
            };

            if (method == "POST")
            {
                parameters["body"] = txtHttpBody.Text;
            }

            AddLog($"[CLI->SRV] http.request: {method} {url}");
            btnHttpSend.IsEnabled = false;

            try
            {
                var response = await _rpc.SendRequestAsync("http.request", parameters);
                if (response.Error != null)
                {
                    var error = response.Error as Dictionary<string, object>;
                    string errMsg = error != null && error.ContainsKey("message") 
                        ? error["message"].ToString() : "Unknown error";
                    txtHttpResponse.Text = $"ERROR: {errMsg}";
                }
                else
                {
                    var result = response.Result as Dictionary<string, object>;
                    if (result != null)
                    {
                        txtHttpResponse.Text = $"Status: {result["status"]}\r\n{result["body"]}";
                    }
                    else
                    {
                        txtHttpResponse.Text = response.Result?.ToString() ?? "";
                    }
                }
            }
            catch (Exception ex)
            {
                txtHttpResponse.Text = $"Exception: {ex.Message}";
            }
            finally
            {
                btnHttpSend.IsEnabled = true;
            }
        }

        // --- WebSocket Test ---

        private async void BtnWsConnect_Click(object sender, RoutedEventArgs e)
        {
            if (_rpc == null || !_rpc.IsConnected) return;

            string url = txtWsUrl.Text;
            AddLog($"[CLI->SRV] ws.connect: {url}");

            try
            {
                var response = await _rpc.SendRequestAsync("ws.connect",
                    new Dictionary<string, object> { { "url", url } });
                
                if (response.Error == null)
                {
                    AddLog("[WSS] Connected");
                    btnWsConnect.IsEnabled = false;
                    btnWsDisconnect.IsEnabled = true;
                    btnWsSend.IsEnabled = true;
                }
                else
                {
                    AddLog("[WSS] Connection failed");
                }
            }
            catch (Exception ex)
            {
                AddLog($"[WSS] Error: {ex.Message}");
            }
        }

        private async void BtnWsDisconnect_Click(object sender, RoutedEventArgs e)
        {
            if (_rpc == null || !_rpc.IsConnected) return;

            try
            {
                await _rpc.SendRequestAsync("ws.disconnect", null);
                AddLog("[WSS] Disconnected");
                btnWsConnect.IsEnabled = true;
                btnWsDisconnect.IsEnabled = false;
                btnWsSend.IsEnabled = false;
            }
            catch (Exception ex)
            {
                AddLog($"[WSS] Error: {ex.Message}");
            }
        }

        private async void BtnWsSend_Click(object sender, RoutedEventArgs e)
        {
            if (_rpc == null || !_rpc.IsConnected) return;

            string message = txtWsMessage.Text;
            AddLog($"[CLI->SRV] ws.send: {message}");

            try
            {
                var response = await _rpc.SendRequestAsync("ws.send",
                    new Dictionary<string, object> { { "message", message } });
                
                if (response.Error == null)
                {
                    AddLog("[WSS] Message sent");
                }
            }
            catch (Exception ex)
            {
                AddLog($"[WSS] Error: {ex.Message}");
            }
        }

        private async void BtnRefreshStatus_Click(object sender, RoutedEventArgs e)
        {
            if (_rpc == null || !_rpc.IsConnected) return;

            try
            {
                var response = await _rpc.SendRequestAsync("get_status", null);
                if (response.Result != null)
                {
                    var result = response.Result as Dictionary<string, object>;
                    if (result != null)
                    {
                        lblServerStatus.Content = $"Clients: {result["pipe_clients"]}, " +
                                                  $"Running: {result["uv_running"]}";
                    }
                }
            }
            catch (Exception ex)
            {
                AddLog($"[ERROR] get_status: {ex.Message}");
            }
        }

        // --- Helpers ---

        private void AddLog(string msg)
        {
            string timestamp = DateTime.Now.ToString("HH:mm:ss.fff");
            lstLog.Items.Insert(0, $"[{timestamp}] {msg}");

            // Keep max 500 entries
            while (lstLog.Items.Count > 500)
            {
                lstLog.Items.RemoveAt(lstLog.Items.Count - 1);
            }
        }

        private static string GetDictionaryValue(object obj, string key, string defaultValue)
        {
            if (obj is Dictionary<string, object> dict && dict.TryGetValue(key, out var val))
            {
                return val?.ToString() ?? defaultValue;
            }
            return defaultValue;
        }

        protected override void OnClosed(EventArgs e)
        {
            _rpc?.Disconnect();
            _rpc?.Dispose();
            base.OnClosed(e);
        }
    }
}
